#include "creation_bar.hpp"

#include "../windows/creation_category_button.hpp"
#include "vecto/application/workspace.hpp"

#include <QtWidgets/QHBoxLayout>

namespace vecto_desktop {

CreationBar::CreationBar(QWidget* parent) : QFrame(parent) {
  for (std::size_t index = 0; index < vecto::application::kCreationCategories.size(); ++index) {
    categories_[index] = new vecto::ui::windows::CreationCategoryButton(
        QString::fromLatin1(vecto::application::kCreationCategories[index]), this);
    const char* segment = index == 0 ? "first" : index == categories_.size() - 1 ? "last" : "middle";
    categories_[index]->setProperty("actionSegment", segment);
  }
}

void CreationBar::arrange() {
  setObjectName(QStringLiteral("creationToolbar"));
  auto* categories_layout = new QHBoxLayout(this);
  categories_layout->setContentsMargins(0, 2, 4, 2);
  categories_layout->setSpacing(0);
  for (auto* category : categories_) categories_layout->addWidget(category);
  setFixedHeight(36);
}

void CreationBar::set_popup_downward(bool downward) {
  for (auto* category : categories_) category->setPopupDownward(downward);
}

}  // namespace vecto_desktop
