#include "instance_controls.hpp"
#include "attribute_group_header.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/instance_overrides.hpp"

namespace vecto::ui::windows {

InstanceControls::InstanceControls(core::EditorServices& editor,
                 std::function<std::optional<core::Uuid>(QPoint)> object_at,
                 std::function<void()> changed,
                 std::function<void(QString)> failed,
                 QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("instanceObjectAttributes"));
  setAccessibleName(QStringLiteral("Instance Object properties"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(2, 2, 2, 2);
  layout->setSpacing(6);

  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Source"), this));
  auto* source_label = new QLabel(QStringLiteral("Reference / Master"), this);
  source_label->setObjectName(QStringLiteral("instanceSourceLabel"));
  layout->addWidget(source_label);
  source_ = new ObjectReferencePicker(
      {[this](std::optional<core::Uuid> source) {
           if (!source) {
             failed_(QStringLiteral("An Instance must reference an object"));
             refresh();
             return;
           }
           const auto result = editor_.hierarchy.set_instance_reference(
               selected_instances(), *source);
           finish(result);
         },
        [this](const core::Uuid& id) {
          return QString::fromStdString(
              std::string(editor_.session.document().name_of(id)));
        },
        std::move(object_at)},
      this);
  source_->setObjectName(QStringLiteral("instanceSourcePicker"));
  source_->setLabels(QStringLiteral("Instance reference object"), QStringLiteral("Unassigned"),
      QStringLiteral("Pick an Instance master from the canvas or Object Manager; keyed sources switch with Step interpolation"),
      QStringLiteral("An Instance requires a source; clearing or resetting is unavailable"));
  source_->setFocusPolicy(Qt::StrongFocus);
  reference_bindings_.leading(editor_, source_,
      {.animatable = true, .addresses = [this] {
        std::vector<core::AnimationPropertyAddress> addresses;
        for (const auto& id : selected_instances())
          addresses.push_back({id, std::string(core::kInstanceSource)});
        return addresses;
      }, .property = std::string(core::kInstanceSource)},
      changed_, failed_, this);
  layout->addWidget(source_);

  make_master_ = new QPushButton(QStringLiteral("Make Instance Master"), this);
  make_master_->setObjectName(QStringLiteral("makeInstanceMaster"));
  make_master_->setAccessibleName(
      QStringLiteral("Make selected Instance the editable master"));
  make_master_->setToolTip(QStringLiteral(
      "Place an editable copy of the master here and replace the old master with an Instance"));
  layout->addWidget(make_master_, 0, Qt::AlignLeft);
  // Overrides: the summary, then each longer command on its own compact row.
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Overrides"), this));
  auto* summary_slot = new QVBoxLayout;
  summary_slot->setContentsMargins(0, 0, 0, 0);
  layout->addLayout(summary_slot);
  // INSTANCE-002: view nodes' overrides relink here; dormant ones no longer find their node.
  reset_overrides_ = new QPushButton(QStringLiteral("Reset All Overrides"), this);
  reset_overrides_->setObjectName(QStringLiteral("instanceResetOverrides"));
  reset_overrides_->setToolTip(QStringLiteral("Relink every overridden property of the selected Instances to their source"));
  layout->addWidget(reset_overrides_, 0, Qt::AlignLeft);
  clear_inactive_ = new QPushButton(QStringLiteral("Clear Inactive Overrides"), this);
  clear_inactive_->setObjectName(QStringLiteral("instanceClearInactiveOverrides"));
  clear_inactive_->setToolTip(QStringLiteral("Remove overrides whose node is no longer part of the source"));
  layout->addWidget(clear_inactive_, 0, Qt::AlignLeft);
  summary_ = new QLabel(this);
  summary_->setObjectName(QStringLiteral("instanceSummary"));
  summary_->setWordWrap(true);
  summary_slot->addWidget(summary_);
  layout->addStretch(1);

  connect(reset_overrides_, &QPushButton::clicked, this, [this] {
    finish(editor_.hierarchy.reset_all_instance_overrides(selected_instances()));
  });
  connect(clear_inactive_, &QPushButton::clicked, this, [this] {
    finish(editor_.hierarchy.clear_inactive_instance_overrides(selected_instances()));
  });
  connect(make_master_, &QPushButton::clicked, this, [this] {
    const auto ids = selected_instances();
    if (ids.size() != 1) return;
    finish(editor_.hierarchy.make_instance_master(ids.front()));
  });
}

void InstanceControls::refresh() {
  refreshing_ = true;
  const auto ids = selected_instances();
  const auto& displayed = editor_.session.displayed_document();
  const core::InstanceIntent* primary = nullptr;
  if (editor_.session.selection().primary)
    primary = displayed.find_instance(*editor_.session.selection().primary);
  if (!primary && !ids.empty()) primary = displayed.find_instance(ids.front());

  if (primary) {
    source_->setReference(primary->source);
    source_->setMixed(std::ranges::any_of(ids, [&](const auto& id) {
      const auto* instance = displayed.find_instance(id);
      return instance && instance->source != primary->source;
    }));
  } else source_->setReference(std::nullopt);
  reference_bindings_.refresh();
  source_->setEnabled(primary != nullptr);
  make_master_->setEnabled(ids.size() == 1);
  std::size_t overrides{}, inactive{};
  for (const auto& id : ids)
    if (const auto* instance = displayed.find_instance(id))
      for (const auto& value : instance->overrides) {
        ++overrides;
        if (!core::instance_override_target(displayed, *instance, value)) ++inactive;
      }
  reset_overrides_->setEnabled(overrides > 0);
  clear_inactive_->setVisible(inactive > 0);
  summary_->setText(overrides == 0 ? QString{}
      : QStringLiteral("%1 overridden propert%2%3").arg(overrides).arg(overrides == 1 ? QStringLiteral("y") : QStringLiteral("ies"))
            .arg(inactive ? QStringLiteral(" · %1 inactive").arg(inactive) : QString{}));
  summary_->setVisible(overrides > 0);
  refreshing_ = false;
}

std::vector<core::Uuid> InstanceControls::selected_instances() const {
std::vector<core::Uuid> result;
for (const auto& id : editor_.session.selection().ordered)
if (editor_.session.document().find_instance(id)) result.push_back(id);
return result;
}

void InstanceControls::finish(const core::ActionResult& result) {
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    refresh();
  } else {
    changed_();
  }
}

}  // namespace vecto::ui::windows
