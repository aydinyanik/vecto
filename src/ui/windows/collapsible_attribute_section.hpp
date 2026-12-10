#pragma once
#include "attribute_group_header.hpp"
#include "property_layout.hpp"
#include "ui_icons.hpp"
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QHBoxLayout>
#include <functional>
#include <vector>

namespace vecto::ui::windows {
// Fold state is disposable UI state; property transactions stay in the Editor.
class CollapsibleAttributeSection final : public QWidget {
 public:
  CollapsibleAttributeSection(QString title,QWidget* content,QWidget* parent=nullptr,bool fill_available_height=false,
                              bool show_divider=true);
  // Builds the content inside the section: moving a finished tree restyles all of it.
  CollapsibleAttributeSection(QString title,const std::function<QWidget*(QWidget* parent)>& make_content,
                              QWidget* parent=nullptr,bool fill_available_height=false,bool show_divider=true);
  ~CollapsibleAttributeSection() override;
  // Every live section (UI thread): panels walk these instead of their whole widget tree.
  [[nodiscard]] static const std::vector<CollapsibleAttributeSection*>& live() noexcept;
  [[nodiscard]] QWidget* content() const noexcept {return content_;}
  [[nodiscard]] bool expanded() const noexcept;
  [[nodiscard]] const QString& sectionKey() const noexcept;
  void setExpanded(bool expanded);
  // The fold a panel restores when it has no remembered state for this key.
  [[nodiscard]] bool defaultExpanded() const noexcept;
  void setDefaultExpanded(bool expanded);
  void setHeaderWidget(QWidget* widget);
 private:
  QString section_key_;
  bool default_expanded_{true};
  QToolButton* toggle_{};
  QHBoxLayout* header_{};
  QWidget* content_{};
};

// Fixed inspector rows grouped under a folding divider. The section is appended
// to `parent`; rows go into the returned column (pair_property_rows applies).
struct AttributeGroup { CollapsibleAttributeSection* section; QVBoxLayout* column; };
AttributeGroup add_attribute_group(QVBoxLayout* parent, const QString& title, QWidget* owner);
}
