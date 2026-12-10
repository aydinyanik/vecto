#pragma once
// The Retarget window's two hierarchy trees (plan section 10.4): the source character's chain parts
// on the left, the target's on the right, each indented by its depth under the character, with a
// line in the chain's colour joining every paired part. Parts no pair moves are dimmed. Read-only;
// the data is the map report's part links.
#include "vecto/core/retarget_map.hpp"

#include <QtGui/QColor>
#include <QtWidgets/QWidget>

#include <vector>

namespace vecto::ui::windows {

class RetargetPartTrees final : public QWidget {
 public:
  explicit RetargetPartTrees(QWidget* parent);

  // Lists both characters' chain parts and joins those `report` pairs, each line in its source
  // chain's colour (character_chain_color of the chain's index).
  void show_parts(const core::Document& document, const core::CharacterDefinition& source,
                  const core::CharacterDefinition& target, const core::RetargetMapReport& report);

  [[nodiscard]] QSize sizeHint() const override;
  [[nodiscard]] QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  struct Row final {
    core::Uuid id;
    QString name;
    int depth{};
    QColor color;  // the chain's colour; invalid for a part in no chain
    bool linked{};
  };
  struct Link final {
    int source_row{};
    int target_row{};
    QColor color;
  };

  [[nodiscard]] static std::vector<Row> rows_for(const core::Document& document,
                                                 const core::CharacterDefinition& definition);
  [[nodiscard]] int row_height() const;
  [[nodiscard]] int column_width() const;

  QString source_title_;
  QString target_title_;
  std::vector<Row> source_rows_;
  std::vector<Row> target_rows_;
  std::vector<Link> links_;
};

}  // namespace vecto::ui::windows
