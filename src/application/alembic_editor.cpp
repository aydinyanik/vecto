#include "vecto/core/editor.hpp"
#include "vecto/core/spatial.hpp"
#include <unordered_set>

namespace vecto::core {
namespace {
bool source_budget(const AlembicReferenceIntent& incoming, const Document& document,
                   const auto& undo, const auto& redo) {
  std::unordered_set<const AlembicSource*> sources;
  std::size_t bytes{};
  const auto account = [&](const auto& source) {
    if (source && sources.insert(source.get()).second) bytes += source->bytes;
  };
  const auto visit = [&](const Document& doc) { for (const auto& group : doc.groups()) if (group.alembic) account(group.alembic->source); };
  account(incoming.source); visit(document);
  for (const auto* history : {&undo, &redo}) for (const auto& entry : *history) {
    if (entry.before.document) visit(*entry.before.document);
    if (entry.after.document) visit(*entry.after.document);
  }
  return bytes <= 512 * 1024 * 1024;
}
ActionResult update_proxies(Document& doc, const Uuid& root, double frame) {
  const auto reference = doc.find_group(root)->alembic;
  const auto* board = doc.owning_artboard(root);
  if (!reference || !reference->source || !board) return {false, "Alembic extraction is unavailable"};
  const auto board_id = board->id;
  const auto& source = *reference->source;
  const double time = std::clamp(source.start_seconds + frame / doc.timeline(board_id).fps,
                               source.start_seconds, source.end_seconds);
  std::vector<Uuid> bindings(source.nodes.size());
  for (std::size_t i = 0; i < source.nodes.size(); ++i) {
    const auto& node = source.nodes[i];
    if (node.schema == AlembicSchema::other) continue;
    const auto pose = sample_alembic_pose(source, i, time);
    if (node.schema == AlembicSchema::camera && (!rigid(SpatialMatrix{pose.matrix}) || !valid_camera(pose.lens)))
      return {false, node.path + ": " + pose.diagnostic};
    Uuid parent = root;
    for (auto ancestor = node.parent; ancestor; ancestor = source.nodes[*ancestor].parent)
      if (!bindings[*ancestor].empty()) { parent = bindings[*ancestor]; break; }
    Uuid proxy;
    for (const auto& group : doc.groups())
      if (group.alembic_proxy && group.alembic_proxy->reference == root &&
          group.alembic_proxy->path == node.path && group.alembic_proxy->schema == node.schema) {
        proxy = group.id; break;
      }
    if (proxy.empty()) {
      TransformIntent transform; transform.spatial.enabled = true;
      proxy = doc.create_group({board_id, parent, doc.children_of(parent)->size()}, transform,
                              node.path.substr(node.path.find_last_of('/') + 1));
    }
    if (proxy.empty()) return {false, "Cannot create an Alembic proxy in this hierarchy"};
    bindings[i] = proxy;
    auto replacement = *doc.find_group(proxy);
    if (node.schema == AlembicSchema::camera) replacement.camera = pose.lens;
    replacement.alembic_proxy = AlembicProxy{root, node.path, node.schema, pose.matrix, pose.visible};
    if (!doc.replace_group(proxy, std::move(replacement))) return {false, "Cannot publish Alembic proxy"};
  }
  if (!doc.finite()) return {false, "Alembic cameras require rigid placement outside generators"};
  return {true, {}};
}
bool valid_prepared(const AlembicReferenceIntent& reference) {
  return !reference.locator.empty() && reference.source && reference.source->fingerprint == reference.fingerprint;
}
} // namespace

ActionResult CameraCommands::place_alembic(AlembicReferenceIntent reference, CreationMode mode) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit || !valid_prepared(reference))
    return {false, "Finish the active edit before importing Alembic"};
  if (!source_budget(reference, editor_.session_.document, editor_.session_.undo, editor_.session_.redo)) return {false, "Alembic sources and history exceed the 512 MiB budget"};
  Editor staged(editor_.session_.document);
  staged.session_.active_artboard_id = editor_.session_.active_artboard_id;
  staged.session_.selection = editor_.session_.selection;
  staged.timeline_.current_frame = editor_.timeline_.current_frame;
  // A reference is a placed source. Explicit modifiers use the shared insertion workflow.
  const auto created = staged.creation.create_group(mode == CreationMode::selection_aware ? CreationMode::normal : mode);
  if (!created.ok) return created;
  const auto roots = staged.session_.selection.ordered;
  for (const auto& root : roots) {
    auto group = *staged.session_.document.find_group(root);
    group.name = "ABC Reference"; group.transform.spatial.enabled = true;
    group.alembic = reference;
    if (!staged.session_.document.replace_group(root, std::move(group))) return {false, "Cannot create ABC Reference"};
    const auto result = update_proxies(staged.session_.document, root, editor_.timeline_.current_frame);
    if (!result.ok) return result;
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(staged.session_.document); editor_.session_.selection = std::move(staged.session_.selection);
  editor_.evaluate(); editor_.push_history("Import Alembic", before);
  return {true, {}};
}
ActionResult CameraCommands::replace_alembic(const Uuid& id, AlembicReferenceIntent reference) {
  const auto* root = editor_.session_.document.find_group(id);
  if (editor_.session_.transaction || editor_.session_.text_edit || !root || !root->alembic || !valid_prepared(reference) ||
      editor_.session_.document.effective_lock(id, LockScope::full_branch)) return {false, "ABC Reference is no longer editable"};
  if (!source_budget(reference, editor_.session_.document, editor_.session_.undo, editor_.session_.redo)) return {false, "Alembic sources and history exceed the 512 MiB budget"};
  auto candidate = editor_.session_.document;
  retain_alembic_poses(candidate, editor_.session.evaluated_document());
  auto replacement = *candidate.find_group(id); replacement.alembic = std::move(reference);
  if (!candidate.replace_group(id, std::move(replacement))) return {false, "Cannot update ABC Reference"};
  const auto result = update_proxies(candidate, id, editor_.timeline_.current_frame);
  if (!result.ok) return result;
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  editor_.evaluate(); editor_.push_history("Reload / Relink Alembic", before);
  return {true, {}};
}
ActionResult CameraCommands::restore_alembic_source(const Uuid& id, std::shared_ptr<const AlembicSource> source) {
  const auto* group = editor_.session_.document.find_group(id);
  if (editor_.session_.transaction || editor_.session_.text_edit || !group || !group->alembic || !source || source->fingerprint != group->alembic->fingerprint)
    return {false, "Alembic revision changed: Reload to accept it; saved camera poses are retained"};
  auto replacement = *group; replacement.alembic->source = std::move(source);
  if (!source_budget(*replacement.alembic, editor_.session_.document, editor_.session_.undo, editor_.session_.redo)) return {false, "Alembic source budget exceeded"};
  if (!editor_.session_.document.replace_group(id, std::move(replacement))) return {false, "Cannot restore Alembic source"};
  editor_.evaluate(); return {true, {}};
}
} // namespace vecto::core
