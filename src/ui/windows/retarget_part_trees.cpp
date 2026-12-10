#include "retarget_part_trees.hpp"

#include "character_edit_state.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"

#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <string_view>
#include <unordered_map>

namespace vecto::ui::windows {
namespace {

constexpr int kGap = 72;      // between the two columns, where the lines run
constexpr int kIndent = 12;   // per hierarchy level
constexpr int kBar = 3;       // the chain colour bar at a row's left edge
constexpr int kMargin = 4;

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

QColor chain_color(std::size_t index) { return QColor::fromRgba(character_chain_color(index)); }

}  // namespace

RetargetPartTrees::RetargetPartTrees(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("animation.retarget.trees"));
  setAccessibleName(QStringLiteral("Paired parts"));
  setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

std::vector<RetargetPartTrees::Row> RetargetPartTrees::rows_for(const core::Document& document,
                                                                const core::CharacterDefinition& definition) {
  std::unordered_map<core::Uuid, std::size_t> chain_of;
  for (std::size_t index = 0; index < definition.chains.size(); ++index)
    for (const auto& part : definition.chains[index].parts) chain_of.emplace(part, index);
  const auto root = definition.root_part.empty() ? definition.owner : definition.root_part;
  std::vector<Row> rows;
  // The character itself, then every chain part and the root part in hierarchy order.
  const auto add = [&](const core::Uuid& id) {
    int depth = 0;
    for (auto parent = document.parent_of(id); parent && *parent != definition.owner; parent = document.parent_of(*parent))
      ++depth;
    if (id == definition.owner) depth = -1;
    auto name = text_of(document.name_of(id));
    if (name.isEmpty()) name = QStringLiteral("Unnamed");
    Row row{id, name, depth + 1, {}, false};
    if (const auto found = chain_of.find(id); found != chain_of.end()) row.color = chain_color(found->second);
    rows.push_back(std::move(row));
  };
  add(definition.owner);
  for (const auto& id : core::character_parts_scope(document, definition.owner))
    if (id == root || chain_of.contains(id)) add(id);
  return rows;
}

void RetargetPartTrees::show_parts(const core::Document& document, const core::CharacterDefinition& source,
                                   const core::CharacterDefinition& target, const core::RetargetMapReport& report) {
  source_title_ = text_of(document.name_of(source.owner));
  target_title_ = text_of(document.name_of(target.owner));
  source_rows_ = rows_for(document, source);
  target_rows_ = rows_for(document, target);
  links_.clear();
  const auto row_of = [](std::vector<Row>& rows, const core::Uuid& id) {
    const auto found = std::ranges::find(rows, id, &Row::id);
    return found == rows.end() ? -1 : int(found - rows.begin());
  };
  const auto link = [&](const core::Uuid& from, const core::Uuid& to, QColor color) {
    const int left = row_of(source_rows_, from);
    const int right = row_of(target_rows_, to);
    if (left < 0 || right < 0) return;
    source_rows_[std::size_t(left)].linked = true;
    target_rows_[std::size_t(right)].linked = true;
    // A target part takes the colour of the source chain that moves it.
    target_rows_[std::size_t(right)].color = color;
    links_.push_back({left, right, color});
  };
  if (!report.source_root.empty() && !report.target_root.empty())
    link(report.source_root, report.target_root, palette().color(QPalette::Mid));
  for (const auto& pair : report.pairs) {
    const auto chain = std::ranges::find(source.chains, pair.pair.source_chain, &core::CharacterChain::id);
    if (chain == source.chains.end()) continue;
    const auto color = chain_color(std::size_t(chain - source.chains.begin()));
    if (pair.pair.transfer == core::RetargetTransfer::off) continue;
    for (const auto& part : pair.parts) link(part.source, part.target, color);
  }
  updateGeometry();
  update();
}

int RetargetPartTrees::row_height() const { return fontMetrics().height() + 4; }

int RetargetPartTrees::column_width() const { return std::max(120, (width() - kGap) / 2); }

QSize RetargetPartTrees::sizeHint() const {
  const auto rows = std::max(source_rows_.size(), target_rows_.size()) + 1;
  return {2 * 160 + kGap, int(rows) * row_height() + 2 * kMargin};
}

QSize RetargetPartTrees::minimumSizeHint() const { return {2 * 120 + kGap, sizeHint().height()}; }

void RetargetPartTrees::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const int line = row_height();
  const int column = column_width();
  const int right_x = column + kGap;
  const auto text = palette().color(QPalette::WindowText);
  auto dim = text;
  dim.setAlphaF(0.45f);
  auto title_font = font();
  title_font.setBold(true);
  const auto metrics = fontMetrics();

  // Titles, then each column's rows below them.
  painter.setFont(title_font);
  painter.setPen(text);
  painter.drawText(QRect(0, kMargin, column, line), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(title_font).elidedText(source_title_, Qt::ElideRight, column));
  painter.drawText(QRect(right_x, kMargin, column, line), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(title_font).elidedText(target_title_, Qt::ElideRight, column));
  painter.setFont(font());
  const auto row_top = [&](int index) { return kMargin + (index + 1) * line; };
  const auto draw_rows = [&](const std::vector<Row>& rows, int left) {
    for (std::size_t index = 0; index < rows.size(); ++index) {
      const auto& row = rows[index];
      const int top = row_top(int(index));
      if (row.color.isValid()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(row.color);
        painter.drawRoundedRect(QRectF(left, top + 3, kBar, line - 6), 1.5, 1.5);
      }
      const int x = left + kBar + 4 + row.depth * kIndent;
      painter.setPen(row.linked || index == 0 ? text : dim);
      painter.drawText(QRect(x, top, std::max(0, left + column - x - 4), line), Qt::AlignLeft | Qt::AlignVCenter,
                       metrics.elidedText(row.name, Qt::ElideRight, std::max(0, left + column - x - 4)));
    }
  };
  draw_rows(source_rows_, 0);
  draw_rows(target_rows_, right_x);

  // A curve from each paired source row to its target row, through the gap.
  painter.setBrush(Qt::NoBrush);
  for (const auto& link : links_) {
    const QPointF from(column - 2, row_top(link.source_row) + line / 2.0);
    const QPointF to(right_x + 1, row_top(link.target_row) + line / 2.0);
    QPainterPath path(from);
    path.cubicTo(from + QPointF(kGap / 2.0, 0), to - QPointF(kGap / 2.0, 0), to);
    painter.setPen(QPen(link.color, 1.5));
    painter.drawPath(path);
  }
}

}  // namespace vecto::ui::windows
