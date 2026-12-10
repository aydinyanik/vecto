#include "setup_path_controls.hpp"
#include "vecto/core/image_intent.hpp"
#include "attribute_help.hpp"
#include "file_browser_dialog.hpp"
#include "inspector_refresh.hpp"
#include "component_animation_controls.hpp"
#include "property_reset.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_media.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/session_commands.hpp"
#ifdef VECTO_LINKED_IMAGES
#include "image_link_job.hpp"
#endif
#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <set>

namespace vecto::ui::windows {
namespace {
QString text(const std::string& value) { return QString::fromUtf8(value); }
bool supported(const core::ImageIntent& image) {
  return core::valid_custom_path_source(image);
}
class PathControl final : public QWidget {
 public:
  PathControl(core::EditorServices& editor, const core::CustomProperty& property, bool mixed,
      std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
      : QWidget(parent), editor_(editor), property_(property.id), changed_(std::move(changed)), failed_(std::move(failed)) {
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    field_ = new QLineEdit(this);
    field_->setObjectName(QStringLiteral("Custom_") + text(core::custom_property_address(property)));
    field_->setAccessibleName(text(property.name));
    initialize_property(field_, text(std::get<std::string>(property.neutral)));
    field_->setText(mixed ? QString{} : text(std::get<std::string>(property.value)));
    field_->setPlaceholderText(mixed ? QStringLiteral("—") : QStringLiteral("Choose a media file"));
    bind_attribute_help(field_, QStringLiteral("library.setup_preset.path_source"));
    authored_property_key(editor_, core::custom_property_address(property), changed_, failed_, field_, this, false);
    auto* browse = new QPushButton(QStringLiteral("Browse…"), this);
    browse->setObjectName(QStringLiteral("CustomPathBrowse"));
    bind_attribute_help(browse, QStringLiteral("library.setup_preset.path_browse"));
    row->addWidget(field_, 1); row->addWidget(browse);
    connect(field_, &QLineEdit::editingFinished, this, [this] { submit(field_->text()); });
    connect(browse, &QPushButton::clicked, this, [this] {
      const auto path = run_file_browser(this, {.mode = FileBrowserMode::open,
          .title = QStringLiteral("Replace Media Source"), .current_path = field_->text()});
      if (!path.isEmpty()) { field_->setText(path); submit(path); }
    });
#ifdef VECTO_LINKED_IMAGES
    timer_.setInterval(30);
    connect(&timer_, &QTimer::timeout, this, [this] { finish(); });
#else
    setEnabled(false);
#endif
  }
  ~PathControl() override {
#ifdef VECTO_LINKED_IMAGES
    job_.cancel();
#endif
  }
  void refresh(const core::PropertyDescriptor& descriptor) {
    if (!isEnabled() || InspectorRefresh::preserve_pending_input(field_, editor_)) return;
    const QSignalBlocker block(field_);
    const auto* value = descriptor.common_value ? std::get_if<std::string>(&*descriptor.common_value) : nullptr;
    field_->setText(!descriptor.mixed && value ? text(*value) : QString{});
    field_->setPlaceholderText(descriptor.mixed ? QStringLiteral("—") : QStringLiteral("Choose a media file"));
  }
 private:
  void fail(const QString& message) {
    std::optional<std::string> value;
    bool mixed{};
    for (const auto& owner : editor_.session.inspected_selection().ordered) {
      const auto* property = editor_.session.document().custom_properties.find(owner, property_);
      const auto* current = property ? std::get_if<std::string>(&property->value) : nullptr;
      if (!current) { mixed = true; continue; }
      if (!value) value = *current;
      else mixed |= *value != *current;
    }
    {
      const QSignalBlocker block(field_);
      field_->setText(!mixed && value ? text(*value) : QString{});
      field_->setPlaceholderText(mixed ? QStringLiteral("—") : QStringLiteral("Choose a media file"));
    }
    failed_(message);
  }
  void submit(const QString& path) {
#ifdef VECTO_LINKED_IMAGES
    if (!isEnabled()) return;
    if (path.isEmpty()) { fail(QStringLiteral("Choose a media file before changing this Path control")); return; }
    request_ = {};
    request_.kind = core::MediaEditKind::relink;
    request_.file = std::filesystem::path(path.toStdU16String());
    std::set<std::string> targets;
    for (const auto& owner : editor_.session.inspected_selection().ordered) {
      const auto* property = editor_.session.document().custom_properties.find(owner, property_);
      if (!property || property->type != core::CustomPropertyType::path) {
        fail(QStringLiteral("The selected Path control is no longer available")); return;
      }
      for (const auto& target : property->media_targets) targets.insert(target.text());
    }
    request_.targets.assign(targets.begin(), targets.end());
    const auto plan = editor_.automation.plan_media_edit(editor_.automation.state(), request_);
    if (plan.refusal) { fail(text(plan.refusal->message)); return; }
    source_ = plan.state;
    std::vector<core::ImageIntent> images;
    const auto locator = request_.file.u8string();
    for (const auto& id : plan.targets) {
      auto image = *editor_.session.document().raster.find_image(id);
      image.locator.assign(locator.begin(), locator.end());
      image.original.reset();
      images.push_back(std::move(image));
    }
    setEnabled(false);
    job_.start(std::move(images), true, {}, false, path_media_resources(editor_.session.document(), plan.targets));
    timer_.start();
#else
    (void)path;
#endif
  }
#ifdef VECTO_LINKED_IMAGES
  void finish() {
    auto result = job_.take();
    if (!result) return;
    timer_.stop(); setEnabled(true);
    if (result->cancelled) return;
    if (!result->error.empty()) { fail(text(result->error)); return; }
    std::vector<core::ImageIntent> images;
    for (const auto& item : result->images) images.push_back(item.intent);
    const auto receipt = editor_.automation.edit_media(source_, request_, std::move(images));
    if (receipt.refusal) { fail(text(receipt.refusal->message)); return; }
    if (receipt.committed && result->owned_sources) result->owned_sources->retain();
    for (auto& item : result->images)
      if (item.pixels) editor_.images.publish_image(core::image_content_key(item.intent), std::move(item.pixels));
    changed_();
  }
  ImageLinkJob job_;
  QTimer timer_;
  core::MediaEditRequest request_;
  core::AutomationState source_;
#endif
  core::EditorServices& editor_;
  core::Uuid property_;
  QLineEdit* field_{};
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
};
}  // namespace

SetupPathSettings::SetupPathSettings(const core::Document& document, std::function<void()> changed, QWidget* parent)
    : QWidget(parent), document_(document) {
  auto* column = new QVBoxLayout(this); column->setContentsMargins(0, 0, 0, 0);
  targets_ = new QListWidget(this);
  targets_->setMaximumHeight(150);
  bind_attribute_help(targets_, QStringLiteral("library.setup_preset.path_targets"));
  for (const auto& image : document.raster.images()) {
    if (!supported(image)) continue;
    auto* item = new QListWidgetItem(text(image.name), targets_);
    item->setData(Qt::UserRole, text(image.id.text()));
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(Qt::Unchecked);
  }
  source_ = new QLineEdit(this); source_->setReadOnly(true);
  bind_attribute_help(source_, QStringLiteral("library.setup_preset.path_default"));
  column->addWidget(targets_); column->addWidget(source_);
  connect(targets_, &QListWidget::itemChanged, this, [changed = std::move(changed)] { changed(); });
}
void SetupPathSettings::set_property(const core::CustomProperty& property) {
  const QSignalBlocker block(targets_);
  for (int i = 0; i < targets_->count(); ++i) {
    auto* item = targets_->item(i);
    const core::Uuid id{item->data(Qt::UserRole).toString().toStdString()};
    item->setCheckState(std::ranges::find(property.media_targets, id) != property.media_targets.end() ? Qt::Checked : Qt::Unchecked);
  }
  const auto* path = std::get_if<std::string>(&property.neutral);
  source_->setText(path ? text(*path) : QString{});
}
void SetupPathSettings::apply(core::CustomProperty& property) const {
  const auto previous = property.media_targets;
  property.media_targets.clear();
  for (int i = 0; i < targets_->count(); ++i)
    if (const auto* item = targets_->item(i); item->checkState() == Qt::Checked)
      property.media_targets.emplace_back(item->data(Qt::UserRole).toString().toStdString());
  if (property.media_targets != previous) {
    const auto* image = property.media_targets.empty() ? nullptr : document_.raster.find_image(property.media_targets.front());
    property.value = property.neutral = image ? image->locator : std::string{};
    source_->setText(image ? text(image->locator) : QString{});
  }
}
QWidget* make_setup_path_control(core::EditorServices& editor, const core::CustomProperty& property,
    bool mixed, std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent) {
  return new PathControl(editor, property, mixed, std::move(changed), std::move(failed), parent);
}
void refresh_setup_path_control(QWidget* widget, const core::PropertyDescriptor& descriptor) {
  if (auto* control = dynamic_cast<PathControl*>(widget)) control->refresh(descriptor);
}
}  // namespace vecto::ui::windows
