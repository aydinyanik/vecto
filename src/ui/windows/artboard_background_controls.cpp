#include "artboard_background_controls.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {

ArtboardBackgroundControls::ArtboardBackgroundControls(core::EditorServices& editor,std::function<void()> changed,
    std::function<void(QString)> failed,QWidget* parent)
  : QWidget(parent),editor_(editor),changed_(std::move(changed)),failed_(std::move(failed)) {
  setObjectName(QStringLiteral("ArtboardBackgroundControls"));
  auto* layout=new QVBoxLayout(this); layout->setContentsMargins(0,0,0,0); layout->setSpacing(3);
  layout->setAlignment(Qt::AlignTop);
  mode_=new QComboBox(this); mode_->setObjectName(QStringLiteral("ArtboardBackgroundMode"));
  mode_->setAccessibleName(QStringLiteral("Artboard background"));
  mode_->addItems({QStringLiteral("Color background"),QStringLiteral("Transparent")});
  bind_combo_default(mode_,0); layout->addWidget(mode_);
  color_=new CompactAppearanceColorControl(QStringLiteral("ArtboardBackground"),false,{
    [this] { return begin(); },
    [this](core::Color color) {
      if(!owns_edit()) return;
      if(editor_.session.active_artboard_id()!=edit_target_) { retire_edit(); refresh(); return; }
      const auto result=editor_.artboards.set_artboard_background(edit_target_,color,std::nullopt);
      if(!result.ok) { failed_(QString::fromStdString(result.message)); retire_edit(); return; }
      color_->setColor(color); changed_();
    },
    [this] { finish(true); }, [this] { finish(false); }, {}},this,core::Color{255,255,255,255});
  color_->setObjectName(QStringLiteral("ArtboardBackgroundColor"));
  layout->addWidget(color_);
  connect(mode_,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int index) {
    retire_edit();
    const auto result=editor_.artboards.set_artboard_background(editor_.session.active_artboard_id(),std::nullopt,index==1);
    if(!result.ok) failed_(QString::fromStdString(result.message));
    else changed_();
    refresh();
  });
  refresh();
}

ArtboardBackgroundControls::~ArtboardBackgroundControls() {
  // Desktop editor members may already be gone when QWidget deletes children.
  // Retire parentless picker/sampler callbacks without reaching their editor.
  retiring_=true; editing_=false; color_->cancelEditing();
}

void ArtboardBackgroundControls::refresh() {
  if(retiring_) return;
  const auto id=editor_.session.active_artboard_id();
  const auto session=editor_.session.document_session_generation();
  if(target_!=id || session_!=session || (editing_ && !owns_edit())) retire_edit();
  target_=id; session_=session;
  const auto* board=editor_.session.document_open() ? editor_.session.document().find_artboard(id) : nullptr;
  const bool enabled=board && !board->locks.contains(core::LockScope::full_branch) &&
      (!editor_.session.transaction_active() || owns_edit()) && !editor_.session.text_edit();
  const QSignalBlocker block(mode_);
  mode_->setCurrentIndex(board && board->transparent_background ? 1 : 0);
  mode_->setEnabled(enabled && !editing_);
  color_->setColor(board ? board->background : core::Color{255,255,255,255});
  color_->setEnabled(enabled && board && !board->transparent_background);
}

bool ArtboardBackgroundControls::owns_edit() const {
  return !retiring_ && editing_ && editor_.session.document_session_generation()==edit_session_ &&
      editor_.artboards.artboard_background_edit_active(edit_target_);
}

bool ArtboardBackgroundControls::begin() {
  if(retiring_ || !isVisible() || editing_) return false;
  refresh();
  if(!color_->isEnabled()) return false;
  const auto result=editor_.artboards.begin_artboard_background_edit(target_);
  if(!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
  edit_target_=target_; edit_session_=session_; editing_=true;
  refresh(); return true;
}

void ArtboardBackgroundControls::finish(bool commit) {
  if(retiring_ || !editing_) return;
  const bool owned=owns_edit(); editing_=false;
  if(owned) {
    // A queued completion cannot write to a newly activated artboard/document.
    const auto result=commit && editor_.session.active_artboard_id()==edit_target_
        ? editor_.session.commit_transaction(false) : editor_.session.cancel_transaction();
    if(!result.ok) failed_(QString::fromStdString(result.message));
    changed_();
  }
  refresh();
}

void ArtboardBackgroundControls::retire_edit() {
  color_->cancelEditing(); // Also invalidates deferred opening and sampling.
  finish(false);
}

void ArtboardBackgroundControls::hideEvent(QHideEvent* event) {
  retire_edit(); QWidget::hideEvent(event);
}

}  // namespace vecto::ui::windows
