#include "assets_panel.hpp"
#include "asset_tag_controller.hpp"
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QToolButton>
#include <algorithm>

namespace vecto::ui::windows {
void AssetsPanel::initialize_tagging(QHBoxLayout* row) {
  tagging_ = new AssetTagController(library_, this, [this]() -> const auto& { return assets_; },
      [this] { return selected_assets(); }, [this] { return work_.valid(); },
      [this](const auto& asset) {
        // Predictions are not searchable until review. Updating every tile,
        // thumbnail and facet for each generated result makes a batch quadratic.
        const auto found = std::ranges::find(assets_, asset.id, &application::LibraryAsset::id);
        if (found != assets_.end()) found->tagging = asset.tagging;
      },
      [this](auto operation) { start(std::move(operation)); });
  auto* button = new QToolButton(this);
  button->setObjectName("AssetLibraryAI"); button->setText("AI");
  button->setToolTip("AI model settings · optional download or custom model");
  button->setAccessibleName("AI model settings"); button->setAutoRaise(true);
  row->addWidget(button);
  connect(button, &QToolButton::clicked, this, &AssetsPanel::manage_tagging);
}
void AssetsPanel::manage_tagging() { if (tagging_) tagging_->show_manager(); }
}  // namespace vecto::ui::windows
