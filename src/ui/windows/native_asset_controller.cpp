#include "native_asset_controller.hpp"
#include "window_header.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/drawing_library.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_poses.hpp"
#include "attribute_help.hpp"
#include "product_dialog.hpp"
#include "setup_interface_editor.hpp"
#include "setup_preset_dialogs.hpp"
#include "ui_theme.hpp"
#include <QtCore/QStandardPaths>
#include <QtCore/QSet>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLineEdit>
#include <fstream>
#include <unordered_set>

namespace vecto::ui::windows {
namespace {
std::filesystem::path path(const QString& value) { return std::filesystem::path(value.toStdU16String()); }
QString text(const std::filesystem::path& value) { return QString::fromStdU16String(value.u16string()); }
// Keeps the window open while the exposed interface is invalid.
void accept_controls(QDialog& dialog, const SetupInterfaceEditor* controls) {
  if (const auto problem = controls ? controls->problem() : std::nullopt) {
    show_message(&dialog, DialogTone::warning, QStringLiteral("Interface"), *problem);
    return;
  }
  dialog.accept();
}
std::vector<std::string> values(const QString& value) {
  std::vector<std::string> result; QSet<QString> known;
  for (auto part : value.split(',')) {
    part = part.trimmed();
    if (!part.isEmpty() && !known.contains(part.toCaseFolded())) {
      known.insert(part.toCaseFolded()); result.push_back(part.toStdString());
    }
  }
  return result;
}
core::Rect selection_bounds(const core::Editor& editor, const std::vector<core::Uuid>& roots) {
  std::unordered_set<std::string> selected;
  for (const auto& root : roots) selected.insert(root.text());
  std::optional<core::Rect> bounds;
  for (const auto& proxy : editor.frame.scene().manipulation_proxies) {
    if (!selected.contains(proxy.owner.text())) continue;
    const auto value = core::transformed_bounds(proxy.local_bounds, proxy.world_matrix);
    bounds = bounds ? core::united(*bounds, value) : value;
  }
  if (!bounds || bounds->empty()) {
    const auto* board = editor.session.document().owning_artboard(roots.front());
    return core::transformed_bounds({0, 0, board->width, board->height}, core::affine_from(board->transform));
  }
  return *bounds;
}
}  // namespace

NativeAssetController::NativeAssetController(core::Editor& editor, Libraries libraries, QWidget* parent,
    std::function<void(QString)> status, std::function<void(std::filesystem::path)> changed)
    : QObject(parent), editor_(editor), libraries_(std::move(libraries)), widget_(parent),
      status_(std::move(status)), changed_(std::move(changed)) {
  timer_ = new QTimer(this); timer_->setInterval(50);
  connect(timer_, &QTimer::timeout, this, &NativeAssetController::finish);
}
NativeAssetController::~NativeAssetController() {
  worker_.request_stop(); if (worker_.joinable()) worker_.join();
  if (result_) remove_owned_resources(result_->resources);
}
void NativeAssetController::remove_owned_resources(const std::filesystem::path& directory) {
  if (directory.empty()) return;
  std::error_code ignored;
  if (std::filesystem::is_regular_file(directory / ".native-placement", ignored)) std::filesystem::remove_all(directory, ignored);
}
void NativeAssetController::begin(const QString& message) {
  busy_ = true; cancelled_ = false;
  session_ = editor_.session.document_session_generation(); document_ = editor_.session.document().id();
  progress_ = new ProgressDialog(widget_, QStringLiteral("Asset Library"), message);
  progress_->setObjectName(QStringLiteral("AssetNativeProgress"));
  progress_->set_cancel_handler([this] { cancelled_ = true; worker_.request_stop(); });
  progress_->show();
  if (status_) status_(message);
  timer_->start();
}
void NativeAssetController::save_selection() { save(std::nullopt); }
void NativeAssetController::save_pose(const core::Uuid& tag, const core::Uuid& pose) { save(std::pair{tag, pose}); }
void NativeAssetController::save_drawings(const core::Uuid& layer, std::optional<std::pair<std::int32_t, std::int32_t>> range) {
  save(std::nullopt, DrawingSave{layer, range});
}
void NativeAssetController::save(std::optional<std::pair<core::Uuid, core::Uuid>> pose, std::optional<DrawingSave> drawings) {
  if (busy_) { if (status_) status_(QStringLiteral("Finish or cancel the current asset operation")); return; }
  const auto& document = editor_.session.document();
  const auto pose_owner = pose ? document.object_constraints.owner_of_tag(pose->first) : std::nullopt;
  const auto* pose_tag = pose ? document.object_constraints.tag(pose->first) : nullptr;
  const auto pose_entry = pose_tag ? std::ranges::find(pose_tag->poses.poses, pose->second, &core::RigPose::id)
                                   : std::vector<core::RigPose>::const_iterator{};
  if (pose && (!pose_owner || pose_entry == pose_tag->poses.poses.end())) {
    if (status_) status_(QStringLiteral("The pose no longer exists")); return;
  }
  if (!editor_.session.document_open() || editor_.session.transaction_active() || editor_.session.text_edit() ||
      (!pose && !drawings && editor_.session.selection().ordered.empty())) {
    if (status_) status_(QStringLiteral("Select objects and finish the current edit before saving to the library")); return;
  }
  QDialog dialog(widget_); dialog.setObjectName(QStringLiteral("AssetNativeSaveDialog"));
  const auto* drawing_layer = drawings ? document.find_group(drawings->layer) : nullptr;
  if (drawings && (!drawing_layer || !drawing_layer->drawing_sheet)) {
    if (status_) status_(QStringLiteral("Select a Drawing Layer to save its drawings")); return;
  }
  dialog.setWindowTitle(pose ? QStringLiteral("Save Pose to Library") : drawings ? QStringLiteral("Save Drawings to Library")
                                                                                 : QStringLiteral("Save Selection to Library"));
  dialog.setMinimumWidth(pose || drawings ? 420 : 960);
  auto* layout = new QFormLayout(&dialog);
  // Libraries are created in the Assets panel (Folder options › New Library…); the last choice is remembered.
  auto* library = new QComboBox(&dialog); library->setObjectName(QStringLiteral("AssetNativeLibrary"));
  bind_attribute_help(library, QStringLiteral("library.save.library"));
  const auto remembered = QSettings().value(QStringLiteral("assets/save_library")).toString();
  for (const auto& [label, folder] : libraries_ ? libraries_() : std::vector<std::pair<QString, std::filesystem::path>>{}) {
    library->addItem(label, text(folder));
    if (text(folder) == remembered) library->setCurrentIndex(library->count() - 1);
  }
  layout->addRow(QStringLiteral("Library"), library);
  auto* name = new QLineEdit(pose ? QString::fromStdString(pose_entry->name)
      : QString::fromStdString(std::string(editor_.session.document().name_of(
            drawings ? drawings->layer : editor_.session.selection().ordered.front()))), &dialog);
  name->setObjectName(QStringLiteral("AssetNativeName")); layout->addRow(QStringLiteral("Name"), name);
  auto* categories = new QLineEdit(&dialog); categories->setObjectName(QStringLiteral("AssetNativeCategories"));
  categories->setPlaceholderText(QStringLiteral("Brand/Marks, UI/Controls")); layout->addRow(QStringLiteral("Categories"), categories);
  auto* tags = new QLineEdit(&dialog); tags->setObjectName(QStringLiteral("AssetNativeTags"));
  tags->setPlaceholderText(QStringLiteral("Comma-separated tags")); layout->addRow(QStringLiteral("Tags"), tags);
  // Pose assets keep the Pose tag: the Assets panel applies them instead of placing them.
  if (pose) { categories->setText(QStringLiteral("Poses")); tags->setText(QStringLiteral("Pose")); }
  // Drawings assets go into a Drawing Layer as drawings and timing (Stage 12c).
  if (drawings) {
    categories->setText(QStringLiteral("Drawings"));
    tags->setText(drawing_layer->drawing_sheet->mouth_chart ? QStringLiteral("Drawings, Mouth Set") : QStringLiteral("Drawings"));
  }
  // Plain selections may mark inputs and expose parameters (docs/plans/setup-presets.md sections 3 and 6).
  std::optional<SetupInterfaceEditor> controls;
  if (!pose && !drawings) controls.emplace(document, application::SetupInterface{}, dialog, false, &editor_);
  QTreeWidget* input_editor = pose || drawings ? nullptr
      : add_setup_input_editor(*layout, dialog, document, document.hierarchy_roots(editor_.session.selection().ordered), {}, &*controls);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog); layout->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] { accept_controls(dialog, controls ? &*controls : nullptr); });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  install_title_bar(dialog, {}, true);
  if (dialog.exec() != QDialog::Accepted) return;
  try {
    auto snapshot = editor_.document_for_save();
    if (pose && !core::isolate_rig_pose(snapshot, pose->first, pose->second))
      throw std::runtime_error("The pose could not be prepared for the library");
    if (drawings && !core::isolate_drawing_cycle(snapshot, drawings->layer, drawings->range))
      throw std::runtime_error("No drawing is exposed in the chosen frames");
    const auto roots = pose ? std::vector{*pose_owner} : drawings ? std::vector{drawings->layer}
                                                                  : snapshot.hierarchy_roots(editor_.session.selection().ordered);
    if (roots.empty()) throw std::runtime_error("The selected objects are no longer available");
    const auto bounds = selection_bounds(editor_, roots);
    const auto* board = snapshot.owning_artboard(roots.front());
    const auto origin = core::inverse_transformed_point({bounds.x + bounds.width * .5, bounds.y + bounds.height * .5}, board->transform);
    if (!origin) throw std::runtime_error("The source artboard has a singular transform");
    const auto target = path(library->currentData().toString());
    if (target.empty()) throw std::runtime_error("Create a library in the Assets panel first");
    QSettings().setValue(QStringLiteral("assets/save_library"), library->currentData().toString());
    const auto asset_name = name->text().trimmed().toStdString();
    application::AssetOrganization organization; organization.tags = values(tags->text());
    if (pose && std::ranges::none_of(organization.tags, [](const std::string& tag) { return QString::fromStdString(tag).compare(QStringLiteral("pose"), Qt::CaseInsensitive) == 0; }))
      organization.tags.push_back("Pose");
    if (drawings && std::ranges::none_of(organization.tags, [](const std::string& tag) { return QString::fromStdString(tag).compare(QStringLiteral("drawings"), Qt::CaseInsensitive) == 0; }))
      organization.tags.push_back("Drawings");
    auto category_values = values(categories->text()); const auto frame = editor_.timeline.current_frame();
    application::validate_asset_metadata(organization, category_values);
    auto inputs = input_editor ? setup_inputs(*input_editor) : std::vector<application::SetupInput>{};
    auto exposed = controls ? controls->controls() : application::SetupInterface{};
    saving_ = true; begin(QStringLiteral("Collecting selection, resources and preview…"));
    worker_ = std::jthread([this, snapshot = std::move(snapshot), roots, origin = *origin, bounds, frame,
        target, asset_name, organization = std::move(organization), category_values = std::move(category_values), inputs = std::move(inputs), exposed = std::move(exposed)](std::stop_token stop) mutable {
      Result result; result.library = target;
      try {
        auto captured = application::capture_native_asset(snapshot, roots, origin, bounds, frame, std::move(inputs), std::move(exposed));
        result.prepared = application::AssetLibrary(target).prepare_selection(std::move(captured), asset_name,
            organization, category_values, prepare_native_preview, stop);
      } catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
      std::lock_guard lock(mutex_); result_ = std::move(result);
    });
  } catch (const std::exception& error) { if (status_) status_(QString::fromUtf8(error.what())); }
}
void NativeAssetController::insert(const application::LibraryAsset& asset, core::CreationMode mode) {
  if (busy_ || !editor_.session.document_open() || editor_.session.transaction_active() || editor_.session.text_edit()) {
    if (status_) status_(QStringLiteral("Finish the current edit or asset operation before insertion")); return;
  }
  destination_ = editor_.document_for_save(); selection_ = editor_.session.selection().ordered; artboard_ = editor_.session.active_artboard_id();
  mode_ = mode; name_ = QString::fromStdString(asset.name); saving_ = false;
  const auto resources = path(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)) /
      "document-resources" / destination_.id().text() / core::make_uuid_v7().text();
  begin(QStringLiteral("Preparing independent native asset resources…"));
  worker_ = std::jthread([this, file = asset.file, resources](std::stop_token stop) {
    Result result; result.resources = resources;
    try {
      result.asset = application::read_native_asset(file);
      std::filesystem::create_directories(resources);
      std::ofstream marker(resources / ".native-placement"); marker << "VECTO-NATIVE-PLACEMENT-1\n"; marker.close();
      if (!marker) throw std::runtime_error("Cannot create document-owned asset resources");
      result.pixels = collect_native_resources(result.asset, resources, stop);
    } catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
}
void NativeAssetController::insert_drawings(const application::LibraryAsset& asset, std::int32_t repeat, bool linked) {
  insert(asset, core::CreationMode::normal);
  if (busy_) inserting_drawings_ = DrawingInsert{asset.id, repeat, linked};
}
void NativeAssetController::apply_pose(const application::LibraryAsset& asset, bool mirrored) {
  if (busy_ || !editor_.session.document_open() || editor_.session.transaction_active() || editor_.session.text_edit()) {
    if (status_) status_(QStringLiteral("Finish the current edit or asset operation before applying a pose")); return;
  }
  destination_ = editor_.document_for_save(); selection_ = editor_.session.selection().ordered; artboard_ = editor_.session.active_artboard_id();
  name_ = QString::fromStdString(asset.name); saving_ = false; applying_pose_ = mirrored;
  pose_frame_ = editor_.timeline.current_frame();
  begin(QStringLiteral("Reading the pose…"));
  worker_ = std::jthread([this, file = asset.file](std::stop_token) {
    Result result;
    try { result.asset = application::read_native_asset(file); }
    catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
}
void NativeAssetController::edit(const application::LibraryAsset& asset, const std::function<QString(const QString&)>& open) {
  if (busy_) { if (status_) status_(QStringLiteral("Finish or cancel the current asset operation")); return; }
  try {
    auto info = application::read_native_asset_info(asset.file.parent_path());
    // Opened as an untitled copy that keeps the saved ids, so the saved inputs can be shown again.
    if (const auto error = open(text(asset.file)); !error.isEmpty()) { if (status_) status_(error); return; }
    edits_[editor_.session.document().id().text()] = {asset.file.parent_path(), asset.name, std::move(info)};
    if (status_) status_(QStringLiteral("Editing %1; Save updates it in the library").arg(QString::fromStdString(asset.name)));
  } catch (const std::exception& error) { if (status_) status_(QString::fromUtf8(error.what())); }
}
bool NativeAssetController::update_edited() {
  if (!editor_.session.document_open()) return false;
  const auto found = edits_.find(editor_.session.document().id().text());
  if (found == edits_.end()) return false;
  if (busy_ || editor_.session.transaction_active() || editor_.session.text_edit()) {
    if (status_) status_(QStringLiteral("Finish the current edit or asset operation before updating the asset")); return true;
  }
  const auto& edit = found->second;
  const auto& document = editor_.session.document();
  // Saved dependencies are collected again from the references that remain.
  std::vector<core::Uuid> roots;
  for (const auto& id : document.artboard().children)
    if (std::ranges::find(edit.info.dependencies, id) == edit.info.dependencies.end()) roots.push_back(id);
  if (roots.empty()) { if (status_) status_(QStringLiteral("Add objects before updating the asset")); return true; }
  std::vector<core::Uuid> checked;
  for (const auto& input : edit.info.inputs)
    for (const auto& id : input.defaults) if (document.contains_node(id)) checked.push_back(id);
  QDialog dialog(widget_); dialog.setObjectName(QStringLiteral("AssetNativeUpdateDialog"));
  dialog.setWindowTitle(QStringLiteral("Update %1").arg(QString::fromStdString(edit.name)));
  dialog.setMinimumWidth(960);
  auto* layout = new QFormLayout(&dialog);
  // The opened copy keeps the saved ids, so the stored interface applies to it directly.
  SetupInterfaceEditor controls(document, edit.info.controls, dialog, false, &editor_);
  auto* input_editor = add_setup_input_editor(*layout, dialog, document, roots, checked, &controls, edit.info.inputs);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog); layout->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] { accept_controls(dialog, &controls); });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  install_title_bar(dialog, {}, true);
  if (dialog.exec() != QDialog::Accepted) return true;
  auto inputs = setup_inputs(*input_editor);
  auto exposed = controls.controls();
  auto snapshot = editor_.session.prepare_save();
  const auto bounds = selection_bounds(editor_, roots);
  const auto frame = editor_.timeline.current_frame();
  updating_ = AssetUpdate{snapshot};
  saving_ = true; begin(QStringLiteral("Updating the library asset…"));
  worker_ = std::jthread([this, document = std::move(snapshot.document), roots, origin = edit.info.origin, bounds, frame,
      contents = edit.contents, name = edit.name, inputs = std::move(inputs), exposed = std::move(exposed)](std::stop_token stop) mutable {
    Result result;
    try {
      auto captured = application::capture_native_asset(document, roots, origin, bounds, frame, std::move(inputs), std::move(exposed));
      application::AssetLibrary::replace_selection(contents, std::move(captured), name, prepare_native_preview, stop);
    } catch (const std::exception& error) { result.error = QString::fromUtf8(error.what()); }
    std::lock_guard lock(mutex_); result_ = std::move(result);
  });
  return true;
}
void NativeAssetController::finish() {
  std::optional<Result> ready;
  { std::lock_guard lock(mutex_); if (!result_) return; ready = std::move(result_); result_.reset(); }
  worker_.join(); timer_->stop(); busy_ = false;
  if (progress_) { progress_->set_cancel_handler({}); progress_->finish(); progress_->deleteLater(); progress_ = nullptr; }
  auto& result = *ready;
  if (updating_) {
    // The library already holds the update; the project is marked saved only if it is unchanged.
    auto update = std::move(*updating_); updating_.reset(); saving_ = false;
    if (result.error.isEmpty()) {
      const auto marked = editor_.session.finish_save({}, update.snapshot);
      if (changed_) changed_({});
      result.error = marked.ok ? QString{} : QString::fromStdString(marked.message);
    }
    if (status_) status_(result.error.isEmpty() ? QStringLiteral("Updated the library asset") : result.error);
    return;
  }
  if (cancelled_ || !editor_.session.document_open() || editor_.session.document_session_generation() != session_ || editor_.session.document().id() != document_)
    result.error = QStringLiteral("Asset operation cancelled; its original document is no longer available");
  QString reused_template;  // set when the document already had the library template
  if (result.error.isEmpty()) {
    core::ActionResult applied;
    if (saving_) applied = editor_.publish_native_asset(document_, result.prepared.edit);
    else if (adding_template_) {
      applied = apply_character_template(result.asset);
      if (applied.ok && !applied.message.empty())
        reused_template = QStringLiteral("%1 is already in this document").arg(name_);
    }
    else if (editor_.document_for_save() != destination_ || editor_.session.selection().ordered != selection_ || editor_.session.active_artboard_id() != artboard_)
      applied = {false, applying_pose_ ? "The pose target changed while it loaded; apply the pose again"
                                       : "The intended insertion target changed; retry placement"};
    else if (applying_pose_ && editor_.timeline.current_frame() != pose_frame_)
      applied = {false, "The frame changed while the pose loaded; apply the pose again"};
    else if (applying_pose_) applied = editor_.drawing_layers.apply_library_pose(result.asset.document, *applying_pose_);
    else if (!inserting_drawings_ && !result.asset.info.inputs.empty()) {
      applied = editor_.apply_setup_preset(result.asset, name_.toStdString(),
          setup_assignments(editor_.session.document(), result.asset.info, selection_));
      if (applied.ok) {
        for (auto& [key, pixels] : result.pixels) editor_.images.publish_image(key, std::move(pixels));
        result.resources.clear();
      }
    } else {
      applied = inserting_drawings_
          ? editor_.drawing_layers.insert_library_drawings(result.asset.document, result.asset.info.roots,
                inserting_drawings_->asset, inserting_drawings_->repeat, inserting_drawings_->linked)
          : editor_.import_native_asset(result.asset, name_.toStdString(), mode_);
      if (applied.ok) {
        for (auto& [key, pixels] : result.pixels) editor_.images.publish_image(key, std::move(pixels));
        result.resources.clear(); // Durable document ownership, including unsaved documents and undo/redo.
      }
    }
    if (!applied.ok) result.error = QString::fromStdString(applied.message);
    else if (changed_) changed_(saving_ ? result.library : std::filesystem::path{});
  }
  remove_owned_resources(result.resources);
  const bool posed = applying_pose_.has_value();
  const bool added_template = adding_template_;
  applying_pose_.reset();
  adding_template_ = false;
  inserting_drawings_.reset();
  if (status_) status_(result.error.isEmpty() ? (saving_ ? QStringLiteral("Saved to library")
      : posed ? QStringLiteral("Applied pose %1").arg(name_)
      : added_template ? (reused_template.isEmpty() ? QStringLiteral("Added character template %1").arg(name_)
                                                    : reused_template)
                       : QStringLiteral("Inserted editable native asset")) : result.error);
}
}  // namespace vecto::ui::windows
