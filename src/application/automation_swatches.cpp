#include "vecto/core/automation_appearance.hpp"
#include "vecto/core/automation_libraries.hpp"
#include "vecto/core/automation_output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/swatch_exchange.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>
#include <unordered_map>

// API-019: a side-effect free describe of the document's swatches and one SwatchCommands step per edit over
// explicit swatches and explicit appearance entries; ASE import/export of explicit files with the panel's codec
// (docs/slices/API-019-libraries.md).
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }
bool ase_extension(const std::filesystem::path& path) {
  auto extension = path.extension().string();
  std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return extension == ".ase";
}
bool valid_name(const std::string& name) { return !name.empty() && name.size() <= kSwatchNameBytes; }
}  // namespace

Refusal validate_ase_source(const std::filesystem::path& path) {
  const auto bytes = path.u8string();
  if (bytes.empty() || !path.is_absolute() || path != path.lexically_normal() || !path.has_filename())
    return refuse("invalid_path", "Use an absolute, normalized file path");
  if (bytes.size() > kDocumentPathBytes) return refuse("limit_exceeded", "Paths are limited to 4096 bytes");
  if (!ase_extension(path)) return refuse("unsupported_format", "Swatch exchange files end in .ase");
  std::error_code error;
  const auto status = std::filesystem::symlink_status(path, error);
  if (!std::filesystem::exists(status)) return refuse("not_found", "The ASE file does not exist");
  if (!std::filesystem::is_regular_file(status)) return refuse("invalid_path", "The path names something other than a regular file");
  const auto size = std::filesystem::file_size(path, error);
  if (error || size == 0) return refuse("unsupported_content", "The ASE file is empty or unreadable");
  if (size > kSwatchAseBytes) return refuse("limit_exceeded", "ASE files are limited to 16 MiB");
  return std::nullopt;
}

SwatchDescribeResult AutomationCommands::describe_swatches(std::span<const std::string> swatches) const {
  SwatchDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (swatches.size() > kSwatchDescribed) { result.refusal = refuse("limit_exceeded", "Describe at most 512 swatches"); return result; }
  const auto& document = editor_.session_.document;
  const auto& store = document.swatches.swatches();
  const auto describe = [&](std::size_t index) {
    const auto& swatch = store.swatches[index];
    SwatchDescription item{&swatch, index, swatch_use_count(document, swatch.id), {}, false};
    auto objects = swatch_using_objects(document, swatch.id);
    if (objects.size() > kSwatchUsedBy) objects.resize(kSwatchUsedBy);
    item.used_by = std::move(objects);
    item.animated = std::ranges::any_of(document.base_animation_tracks(), [&](const AnimationTrack& track) {
      return track.owner == swatch.id && !track.keys.empty();
    });
    result.swatches.push_back(std::move(item));
  };
  if (swatches.empty()) {
    for (std::size_t i = 0; i < store.swatches.size(); ++i) {
      if (result.swatches.size() == kSwatchDescribed) { result.truncated = true; break; }
      describe(i);
    }
  } else {
    for (const auto& name : swatches) {
      const auto found = std::ranges::find_if(store.swatches, [&](const SwatchIntent& s) { return s.id.text() == name; });
      if (found == store.swatches.end()) result.refused.push_back({name, {}, "not_found"});
      else describe(static_cast<std::size_t>(found - store.swatches.begin()));
    }
    if (!result.refused.empty()) {
      result.swatches.clear();
      result.refusal = refuse("refused_targets", "One or more swatches do not exist");
      return result;
    }
  }
  for (const auto& group : store.groups) result.groups.push_back(&group);
  result.recent = store.recent;
  result.document_colors = document_colors(document);
  if (result.document_colors.size() > kSwatchDocumentColors) result.document_colors.resize(kSwatchDocumentColors);
  return result;
}

SwatchEditReceipt AutomationCommands::edit_swatches(const AutomationState& expected, const SwatchEditRequest& request) {
  auto& session = editor_.session_;
  SwatchEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  const auto unchanged = [&] { receipt.committed = true; return finish(); };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = session.document;
  const auto& store = document.swatches.swatches();
  const auto kind = request.kind;
  const auto swatch_of = [&](const std::string& name) -> const SwatchIntent* {
    const auto found = std::ranges::find_if(store.swatches, [&](const SwatchIntent& s) { return s.id.text() == name; });
    return found == store.swatches.end() ? nullptr : &*found;
  };
  const auto group_of = [&](const std::string& name) -> const SwatchGroupIntent* {
    const auto found = std::ranges::find_if(store.groups, [&](const SwatchGroupIntent& g) { return g.id.text() == name; });
    return found == store.groups.end() ? nullptr : &*found;
  };
  // Every named swatch must exist; one refused name refuses the call.
  std::vector<const SwatchIntent*> named;
  const bool many = kind == SwatchEditKind::edit || kind == SwatchEditKind::remove;
  const bool one = kind == SwatchEditKind::rename || kind == SwatchEditKind::duplicate || kind == SwatchEditKind::move ||
                   kind == SwatchEditKind::set_type || kind == SwatchEditKind::apply || kind == SwatchEditKind::replace;
  if (many || one) {
    if (request.swatches.empty() || request.swatches.size() > (one ? 1 : kSwatchTargets))
      return finish(refuse(one ? "invalid_request" : "limit_exceeded", one ? "Name exactly one swatch" : "Name 1 to 64 swatches"));
    for (const auto& name : request.swatches) {
      const auto* swatch = swatch_of(name);
      if (!swatch) receipt.refused.push_back({name, {}, "not_found"});
      else if (std::ranges::find(named, swatch) != named.end()) return finish(refuse("invalid_request", "A swatch is listed twice"));
      else named.push_back(swatch);
    }
    if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more swatches do not exist; nothing changed"));
  }
  const bool group_kind = kind == SwatchEditKind::rename_group || kind == SwatchEditKind::collapse_group ||
                          kind == SwatchEditKind::remove_group;
  const SwatchGroupIntent* group = nullptr;
  if (group_kind || ((kind == SwatchEditKind::create || kind == SwatchEditKind::move) && !request.group.empty())) {
    group = group_of(request.group);
    if (!group) return finish(refuse("not_found", "No swatch group " + request.group));
  }
  const bool named_kind = kind == SwatchEditKind::create || kind == SwatchEditKind::create_group ||
                          kind == SwatchEditKind::rename || kind == SwatchEditKind::rename_group || kind == SwatchEditKind::convert;
  if (named_kind && !valid_name(request.name)) return finish(refuse("invalid_request", "Names are 1 to 256 bytes"));
  const auto stops_valid = [&] {
    return request.stops.size() >= 2 && request.stops.size() <= kSwatchStops &&
           std::ranges::all_of(request.stops, [](const GradientStop& s) { return s.offset >= 0 && s.offset <= 1 && valid_color(s.color); });
  };

  // Apply / Make Unique: explicit entry colours, gradient stop colours or (gradient swatches) fill ramps.
  std::vector<AnimationPropertyAddress> addresses;
  if (kind == SwatchEditKind::apply || kind == SwatchEditKind::make_unique || kind == SwatchEditKind::link_colors) {
    if (request.entries.empty() || request.entries.size() > kSwatchTargets)
      return finish(refuse("limit_exceeded", "Name 1 to 64 entries"));
    if (kind == SwatchEditKind::link_colors && request.entries.size() < 2)
      return finish(refuse("invalid_request", "link_colors names the source entry first, then 1 to 63 target entries"));
    const bool gradient = kind == SwatchEditKind::apply && named.front()->kind == SwatchKind::gradient;
    const bool linking = kind == SwatchEditKind::link_colors ||
        (kind == SwatchEditKind::apply && (request.mode == SwatchApplyMode::link ||
        (request.mode == SwatchApplyMode::automatic && named.front()->type != SwatchType::plain)));
    if (kind == SwatchEditKind::apply && request.mode == SwatchApplyMode::link && named.front()->type == SwatchType::plain)
      return finish(refuse("not_applicable", "Plain swatches copy their value; convert to Global to link"));
    std::unordered_map<std::string_view, Uuid> nodes;  // existing nodes only: untrusted text is never interned
    for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
    for (const auto& ref : request.entries) {
      const auto node = nodes.find(ref.target);
      if (node == nodes.end()) { receipt.refused.push_back({ref.target, ref.entry, "not_found"}); continue; }
      const auto owner = node->second;
      if (!appearance_editable(document, owner)) { receipt.refused.push_back({ref.target, ref.entry, "not_applicable"}); continue; }
      if (document.effective_lock(owner, LockScope::full_branch)) { receipt.refused.push_back({ref.target, ref.entry, "locked"}); continue; }
      const auto* entries = document.appearance.appearance_entries({AppearanceOwnerKind::base, owner});
      const auto entry = entries ? std::ranges::find_if(*entries, [&](const AppearanceEntry& e) { return e.id.text() == ref.entry; })
                                 : std::vector<AppearanceEntry>::const_iterator{};
      if (!entries || entry == entries->end()) return finish(refuse("unknown_entry", "The target has no appearance entry " + ref.entry));
      AnimationPropertyAddress address{owner, appearance_color_animation_property(entry->id)};
      if (!ref.stop.empty()) {
        const auto stop = std::ranges::find_if(entry->material.stops, [&](const GradientStop& s) { return s.id.text() == ref.stop; });
        if (gradient || entry->kind != AppearanceEntryKind::fill || stop == entry->material.stops.end())
          return finish(refuse("unknown_stop", "The entry has no gradient stop " + ref.stop));
        address.property = gradient_stop_animation_property(entry->id, stop->id, "color", false);
      } else if (gradient) {
        if (entry->kind != AppearanceEntryKind::fill || entry->material.type == FillMaterialType::solid ||
            entry->material.type == FillMaterialType::unknown) {
          receipt.refused.push_back({ref.target, ref.entry, "not_applicable"});
          continue;
        }
        address.property = gradient_field_property(entry->id, false);
      }
      if (std::ranges::find(addresses, address) != addresses.end()) return finish(refuse("invalid_request", "An entry is listed twice"));
      // link_colors: a keyed source still links (its keys move onto the new swatch).
      const bool link_source = kind == SwatchEditKind::link_colors && &ref == &request.entries.front();
      if (linking && !gradient &&
          !(link_source ? swatch_link_source_eligible(document, address) : swatch_linkable(document, address))) {
        receipt.refused.push_back({ref.target, ref.entry, "not_applicable"});
        continue;
      }
      addresses.push_back(std::move(address));
    }
    if (!receipt.refused.empty()) return finish(refuse("refused_targets", "One or more entries cannot take the swatch; nothing changed"));
  }

  const auto history = session.history_revision;
  ActionResult result{true, {}};
  Uuid created;
  switch (kind) {
    case SwatchEditKind::create:
      if (request.color.has_value() == !request.stops.empty())
        return finish(refuse("invalid_request", "A new swatch has either a color or 2 to 256 stops"));
      if (request.color) {
        result = editor_.swatches.create_swatch(request.name, *request.color, request.type, group ? group->id : Uuid{}, &created);
      } else {
        if (!stops_valid()) return finish(refuse("invalid_request", "Stops are 2 to 256 {offset 0-1, color}"));
        auto stops = request.stops;
        for (auto& stop : stops) stop.id = make_uuid_v7();
        result = editor_.swatches.create_gradient_swatch(request.name, std::move(stops), request.type,
                                                         group ? group->id : Uuid{}, &created);
      }
      break;
    case SwatchEditKind::create_group: result = editor_.swatches.create_swatch_group(request.name, &created); break;
    case SwatchEditKind::rename:
      if (named.front()->name == request.name) return unchanged();  // nothing to change
      result = editor_.swatches.rename_swatch(named.front()->id, request.name);
      break;
    case SwatchEditKind::rename_group:
      if (group->name == request.name) return unchanged();
      result = editor_.swatches.rename_swatch_group(group->id, request.name);
      break;
    case SwatchEditKind::collapse_group:
      if (group->collapsed == request.flag) return unchanged();
      result = editor_.swatches.set_swatch_group_collapsed(group->id, request.flag);
      break;
    case SwatchEditKind::duplicate: result = editor_.swatches.duplicate_swatch(named.front()->id, &created); break;
    case SwatchEditKind::move:
      if (!request.index) return finish(refuse("invalid_request", "move needs an index"));
      result = editor_.swatches.move_swatch(named.front()->id, group ? group->id : Uuid{}, *request.index);
      break;
    case SwatchEditKind::remove: {
      std::vector<Uuid> ids;
      for (const auto* swatch : named) ids.push_back(swatch->id);
      result = editor_.swatches.delete_swatches(ids);
      break;
    }
    case SwatchEditKind::remove_group: result = editor_.swatches.delete_swatch_group(group->id, request.flag); break;
    case SwatchEditKind::set_type:
      if (named.front()->type == request.type) return unchanged();
      result = editor_.swatches.set_swatch_type(named.front()->id, request.type);
      break;
    case SwatchEditKind::edit: {
      const bool gradient = named.front()->kind == SwatchKind::gradient;
      if (request.color.has_value() == !request.stops.empty())
        return finish(refuse("invalid_request", "An edit sets either a color or a gradient swatch's stops"));
      if (request.color) {
        if (std::ranges::any_of(named, [](const SwatchIntent* s) { return s->kind != SwatchKind::color; }))
          return finish(refuse("not_applicable", "Gradient swatches take stops, not a color"));
        std::vector<Uuid> ids;
        for (const auto* swatch : named) ids.push_back(swatch->id);
        result = editor_.swatches.edit_swatch_color(ids, *request.color);
      } else {
        if (named.size() != 1 || !gradient) return finish(refuse("not_applicable", "Stops edit exactly one gradient swatch"));
        if (!stops_valid()) return finish(refuse("invalid_request", "Stops are 2 to 256 {offset 0-1, color}"));
        auto stops = request.stops;  // existing stop identities are kept by position
        for (std::size_t i = 0; i < stops.size(); ++i)
          stops[i].id = i < named.front()->stops.size() ? named.front()->stops[i].id : make_uuid_v7();
        result = editor_.swatches.edit_swatch_stops(named.front()->id, std::move(stops));
      }
      break;
    }
    case SwatchEditKind::apply: result = editor_.swatches.apply_swatch(named.front()->id, addresses, request.mode); break;
    case SwatchEditKind::make_unique: result = editor_.swatches.make_swatch_links_unique(addresses); break;
    case SwatchEditKind::replace: {
      const auto* to = swatch_of(request.to);
      if (!to) return finish(refuse("not_found", "No swatch " + request.to));
      if (to == named.front()) return finish(refuse("invalid_request", "Replace needs two different swatches"));
      result = editor_.swatches.replace_swatch(named.front()->id, to->id);
      break;
    }
    case SwatchEditKind::link_colors: {
      const std::vector<AnimationPropertyAddress> targets(addresses.begin() + 1, addresses.end());
      result = editor_.swatches.link_colors(addresses.front(), targets, &created);
      break;
    }
    case SwatchEditKind::convert:
      if (!request.color) return finish(refuse("invalid_request", "convert needs a color"));
      result = editor_.swatches.convert_color_to_global_swatch(*request.color, request.name, &created);
      break;
    case SwatchEditKind::sort:
      if (request.sort == SwatchSort::manual) return finish(refuse("invalid_request", "Sort by hue, luma or hue_then_luma"));
      result = editor_.swatches.apply_swatch_sort_order(request.sort);
      break;
    case SwatchEditKind::import_ase: {
      if (auto refusal = validate_ase_source(request.path)) return finish(std::move(refusal));
      std::ifstream input(request.path, std::ios::binary);
      const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
      if (!input.good() && !input.eof()) return finish(refuse("unsupported_content", "The ASE file could not be read"));
      std::string error;
      const auto decoded = decode_ase(bytes, error);
      if (!decoded) return finish(refuse("unsupported_content", "Import ASE failed: " + error));
      SwatchTransfer transfer;
      const auto label = request.path.filename().u8string();
      result = editor_.swatches.import_swatches(decoded->swatches, {}, std::string(label.begin(), label.end()), {},
                                                "Import ASE", &transfer);
      for (const auto& [source, target] : transfer.mapped) receipt.created.push_back(target);
      if (result.ok && decoded->gray_converted)
        result.message += " · " + std::to_string(decoded->gray_converted) + " Gray converted to RGB";
      break;
    }
    case SwatchEditKind::export_ase: {
      if (!ase_extension(request.path)) return finish(refuse("unsupported_format", "Swatch exchange files end in .ase"));
      if (auto refusal = validate_output_destination(request.path, request.flag)) return finish(std::move(refusal));
      const auto encoded = encode_ase(document);
      if (!encoded.error.empty()) {
        return finish(refuse("operation_failed", encoded.error));
      }
      std::ofstream output(request.path, std::ios::binary | std::ios::trunc);
      output.write(reinterpret_cast<const char*>(encoded.bytes.data()), static_cast<std::streamsize>(encoded.bytes.size()));
      output.close();
      if (!output) return finish(refuse("operation_failed", "The ASE file could not be written"));
      receipt.exported = encoded.exported;
      receipt.skipped_gradients = encoded.skipped_gradients;
      receipt.animated = encoded.animated;
      receipt.translucent = encoded.translucent;
      receipt.bytes = encoded.bytes.size();
      const auto spots = static_cast<std::size_t>(std::ranges::count(store.swatches, SwatchType::spot, &SwatchIntent::type));
      receipt.message = ase_export_summary(encoded, spots);
      receipt.committed = true;
      return finish();
    }
  }
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  if (!created.text().empty() && kind != SwatchEditKind::import_ase) receipt.created.push_back(created);
  receipt.message = result.message;
  receipt.committed = true;
  receipt.history_recorded = session.history_revision != history;
  if (receipt.history_recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}
}  // namespace vecto::core
