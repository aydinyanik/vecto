#include "lottie_export_window_state.hpp"
#include "vecto/core/editor.hpp"
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QScrollBar>
#include "lottie_export_widgets.hpp"
#include <algorithm>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace vecto::ui::windows {
namespace {
using application::LottieRow;
using RowIndex=std::unordered_map<std::string,const LottieRow*>;
QString breadcrumb(const LottieRow& row,const RowIndex& rows,const QString& fallback) {
  QStringList names;auto parent=row.parent;std::size_t depth{};
  while(rows.contains(parent) && depth++<128) { const auto& value=*rows.at(parent);names.prepend(QString::fromStdString(value.name));parent=value.parent; }
  return names.empty()?fallback:names.join(QStringLiteral(" / "));
}
class ReportItem final : public QTreeWidgetItem {
 public:
  bool operator<(const QTreeWidgetItem& other) const override {
    const auto column=treeWidget()->sortColumn();
    if(column>=2)return data(column,Qt::UserRole).toULongLong()<other.data(column,Qt::UserRole).toULongLong();
    return QTreeWidgetItem::operator<(other);
  }
};
std::unordered_set<std::string> expanded(QTreeWidget* tree) {
  std::unordered_set<std::string> result;
  for(QTreeWidgetItemIterator it(tree);*it;++it)if((*it)->isExpanded())result.insert((*it)->data(0,Qt::UserRole).toString().toStdString());
  return result;
}
}
void LottieExportWindow::rebuild_report() {
  auto& s=*state_;s.syncing=true;
  const auto selected=s.report->currentItem()?s.report->currentItem()->data(0,Qt::UserRole).toString():QString{};
  const int hierarchy_scroll=s.hierarchy->verticalScrollBar()->value();
  const auto left_expanded=expanded(s.hierarchy),center_expanded=expanded(s.report);
  const bool initial=s.hierarchy->topLevelItemCount()==0;
  s.hierarchy->clear();s.report->clear();s.report->setSortingEnabled(false);
  s.report->setRootIsDecorated(s.order->currentIndex()==1);
  if(s.candidate) {
    RowIndex rows;for(const auto& row:s.candidate->rows)rows.emplace(row.id,&row);
    std::size_t maximum{};
    for(const auto& row:s.candidate->rows)maximum=std::max(maximum,row.bytes.total());
    const auto populate=[&](QTreeWidget* tree,bool nested,const auto& expanded_ids) {
      std::unordered_map<std::string,QTreeWidgetItem*> items;
      for(const auto& row:s.candidate->rows) {
        if(tree==s.hierarchy && (row.source.text().empty() || (!row.tag && row.id!=row.source.text())))continue;
        auto* item=new ReportItem;items.emplace(row.id,item);
        item->setData(0,Qt::UserRole,QString::fromStdString(row.id));item->setText(0,QString::fromStdString(row.name));
        const auto path=breadcrumb(row,rows,QString::fromStdString(s.candidate->name));
        item->setIcon(0,lottie_ui::source_icon(s.editor.session.document(),row,{26,26},devicePixelRatioF()));
        item->setData(0,lottie_ui::breadcrumb_role,path);item->setData(0,lottie_ui::status_role,static_cast<int>(row.status));
        item->setData(0,lottie_ui::status_icon_role,lottie_ui::status_icon(row.status,devicePixelRatioF()));
        item->setData(0,lottie_ui::size_fraction_role,maximum?double(row.bytes.total())/double(maximum):0.);
        item->setData(0,Qt::AccessibleTextRole,QStringLiteral("%1, %2, %3").arg(QString::fromStdString(row.name),lottie_ui::status_text(row),path));
        item->setToolTip(0,QStringLiteral("%1\n%2\n%3").arg(path,lottie_ui::status_text(row),QString::fromStdString(row.reason)));
        if(tree==s.report) {
          item->setText(1,lottie_ui::status_text(row));
          item->setText(2,s.candidate->exportable()?lottie_ui::byte_text(row.bytes.total()):QStringLiteral("—"));
          item->setToolTip(2,QStringLiteral("%1 raw bytes attributed only to this row; descendants are separate contributions.").arg(qulonglong(row.bytes.total())));
          item->setData(2,Qt::UserRole,qulonglong(row.bytes.total()));
          item->setText(3,QString::number(qulonglong(row.stored_keys)));item->setData(3,Qt::UserRole,qulonglong(row.stored_keys));
          item->setText(4,QString::number(qulonglong(row.paths)));item->setData(4,Qt::UserRole,qulonglong(row.paths));
        }
      }
      for(const auto& row:s.candidate->rows)if(const auto found=items.find(row.id);found!=items.end()) {
        auto* item=found->second;const auto parent=items.find(row.parent);
        if(nested && parent!=items.end() && parent->second!=item)parent->second->addChild(item);else tree->addTopLevelItem(item);
      }
      for(const auto& [id,item]:items) {
        item->setExpanded(initial || expanded_ids.contains(id));
        if(QString::fromStdString(id)==selected)tree->setCurrentItem(item);
      }
    };
    populate(s.hierarchy,true,left_expanded);populate(s.report,s.order->currentIndex()==1,center_expanded);
    s.report->setSortingEnabled(s.order->currentIndex()==0);
    if(s.order->currentIndex()==0)s.report->sortItems(s.report->sortColumn(),s.report->header()->sortIndicatorOrder());
    if(!s.report->currentItem()) {
      QTreeWidgetItem* choice=s.report->topLevelItemCount()?s.report->topLevelItem(0):nullptr;
      for(QTreeWidgetItemIterator it(s.report);*it;++it)if((*it)->data(0,lottie_ui::status_role).toInt()==int(application::LottieStatus::blocked)) { choice=*it;break; }
      s.report->setCurrentItem(choice);
      if(choice)for(QTreeWidgetItemIterator it(s.hierarchy);*it;++it)if((*it)->data(0,Qt::UserRole)==choice->data(0,Qt::UserRole)) { s.hierarchy->setCurrentItem(*it);break; }
    }
    s.hierarchy->doItemsLayout();s.hierarchy->verticalScrollBar()->setValue(initial?0:hierarchy_scroll);
    std::size_t objects{},contributors{},paths{},keys{},issues{},assets{},conversions{},rasters{};
    for(const auto& row:s.candidate->rows) {
      objects+=!row.tag && row.id==row.source.text() && row.source!=s.candidate->artboard;
      contributors+=row.paths>0;paths+=row.paths;keys+=row.stored_keys;
      issues+=row.status==application::LottieStatus::blocked;assets+=row.bytes.assets>0;
      conversions+=row.status==application::LottieStatus::vector_conversion;rasters+=row.status==application::LottieStatus::raster_fallback;
    }
    s.summary_values[0]->setText(QStringLiteral("<b>%1</b> %2").arg(qulonglong(objects)).arg(objects==1?QStringLiteral("object"):QStringLiteral("objects")));
    s.summary_values[1]->setText(QStringLiteral("<b>%1</b> blocked").arg(qulonglong(issues)));
    s.summary_values[2]->setText(QStringLiteral("<b>%1</b> %2%3").arg(qulonglong(conversions)).arg(conversions==1?QStringLiteral("conversion"):QStringLiteral("conversions"),
        rasters?QStringLiteral(" · <b>%1</b> raster").arg(qulonglong(rasters)):QString()));
    s.summary_values[2]->setToolTip(QStringLiteral("%1 vector %2, %3 raster %4").arg(qulonglong(conversions)).arg(conversions==1?QStringLiteral("conversion"):QStringLiteral("conversions"))
        .arg(qulonglong(rasters)).arg(rasters==1?QStringLiteral("fallback"):QStringLiteral("fallbacks")));
    s.summary_values[3]->setText(QStringLiteral("<b>%1</b> stored %2").arg(qulonglong(keys)).arg(keys==1?QStringLiteral("key"):QStringLiteral("keys")));
    const auto sidecars=s.candidate->sidecar_bytes();
    s.summary_values[4]->setText(QStringLiteral("%1 JSON  <b>%2</b>%3").arg(s.candidate->exportable()?QStringLiteral("Raw"):QStringLiteral("Partial"),
        s.candidate->exportable()?lottie_ui::byte_text(s.candidate->json.size()):QStringLiteral("—"),
        sidecars && s.candidate->exportable()?QStringLiteral(" + %1 PNG").arg(lottie_ui::byte_text(sidecars)):QString()));
    s.summary_values[4]->setToolTip(QStringLiteral("%1 bytes · minified JSON including all overhead%2").arg(qulonglong(s.candidate->json.size()))
        .arg(sidecars?QStringLiteral("\n%1 bytes in %2 sidecar PNG files (images/)").arg(qulonglong(sidecars)).arg(s.candidate->assets.size()):QString()));
    s.summary->setText(issues?QStringLiteral("%1 blocked %2 attention").arg(qulonglong(issues)).arg(issues==1?QStringLiteral("contribution needs"):QStringLiteral("contributions need")):
        !s.candidate->exportable()?QStringLiteral("Analysis incomplete · Review the diagnostics"):
        s.candidate->gamut_clipped_samples?QStringLiteral("Ready to export · %1 wide-gamut color %2 clipped to sRGB, Lottie's only color space")
            .arg(qulonglong(s.candidate->gamut_clipped_samples)).arg(s.candidate->gamut_clipped_samples==1?QStringLiteral("sample"):QStringLiteral("samples")):
        QStringLiteral("Ready to export · Source artboard remains editable"));
    if(issues)lottie_ui::set_status_label_color(*s.summary,application::LottieStatus::blocked);
    else if(s.candidate->exportable() && s.candidate->gamut_clipped_samples)
      lottie_ui::set_status_label_color(*s.summary,application::LottieStatus::vector_conversion);
    else { s.summary->setProperty("lottieStatusColor",QVariant{});s.summary->setStyleSheet(QStringLiteral("color:#D9DDD1;")); }
    s.report_note->setToolTip(QStringLiteral("%1 painted contributors · %2 stored paths · %3 precompositions\nEvery raw byte is attributed once; tree grouping does not add costs.")
        .arg(qulonglong(contributors)).arg(qulonglong(paths)).arg(qulonglong(assets)));
  } else {
    const QStringList pending{QStringLiteral("— objects"),QStringLiteral("— blocked"),QStringLiteral("— conversions"),QStringLiteral("— stored keys"),QStringLiteral("Raw JSON —")};
    for(int i=0;i<pending.size();++i)s.summary_values[std::size_t(i)]->setText(pending[i]);
    s.summary->setText(QStringLiteral("Analyze the current artboard to measure output."));s.report_note->setText(QStringLiteral("Waiting for analysis"));
  }
  // Reserve the complete rich-text costs before the trailing status takes spare width.
  for(std::size_t i=0;i<s.summary_values.size();++i) {
    auto* value=s.summary_values[i];value->setMinimumWidth(value->sizeHint().width());
    auto* cell=s.summary_cells[i];cell->setMinimumWidth(cell->layout()->minimumSize().width());
  }
  s.syncing=false;filter_report();details();refresh_actions();
}
void LottieExportWindow::filter_report() {
  auto& s=*state_;if(!s.candidate)return;
  const auto search=s.search->text();const auto status=s.filter->currentIndex();
  std::unordered_map<std::string,bool> matches;
  std::size_t count{};
  for(const auto& row:s.candidate->rows) {
    const bool text=search.isEmpty() || QString::fromStdString(row.name+" "+row.reason+" "+row.id).contains(search,Qt::CaseInsensitive);
    const bool match=text && (!status || static_cast<int>(row.status)==status-1);
    matches[row.id]=match;count+=match;
  }
  const auto apply=[&](auto&& self,QTreeWidgetItem* item)->bool {
    bool visible=matches[item->data(0,Qt::UserRole).toString().toStdString()];
    for(int i=0;i<item->childCount();++i)visible=self(self,item->child(i)) || visible;
    item->setHidden(!visible);return visible;
  };
  for(auto* tree:{s.hierarchy,s.report})for(int i=0;i<tree->topLevelItemCount();++i)apply(apply,tree->topLevelItem(i));
  const bool artwork=std::ranges::any_of(s.candidate->rows,[](const auto& row){return row.paths>0 && row.id!="background";});
  s.empty->setText(!count?QStringLiteral("No matching report rows — clear search or change the status filter."):
      !s.candidate->diagnostic.empty()?QString::fromStdString(s.candidate->diagnostic):
      !artwork && s.candidate->exportable()?QStringLiteral("Empty artboard — valid background-only or transparent composition."):QString{});
  s.empty->setVisible(!s.empty->text().isEmpty());
  s.report_note->setText(QStringLiteral("%1 contributions shown · %2").arg(qulonglong(count)).arg(
      s.candidate->exportable()?QStringLiteral("Measured sizes include JSON overhead"):QStringLiteral("Partial analysis · Unresolved output is not serialized")));
}
namespace {
// Object rows that reach the output, and excluded rows so they can be included again.
bool excludable(const application::LottieCandidate& candidate,const application::LottieRow& row,const application::LottieRecipe& draft) {
  return !row.tag && row.id==row.source.text() && row.source!=candidate.artboard &&
      (row.status!=application::LottieStatus::not_in_output || draft.excluded.contains(row.id));
}
} // namespace
void LottieExportWindow::refresh_row_choices() {
  auto& s=*state_;
  std::size_t selected{},outputs{},rasters{};std::set<int> output_values,densities;
  if(s.candidate)for(const auto* item:s.report->selectedItems()) {
    ++selected;const auto id=item->data(0,Qt::UserRole).toString().toStdString();
    const auto row=std::ranges::find(s.candidate->rows,id,&application::LottieRow::id);
    if(row==s.candidate->rows.end())continue;
    if(excludable(*s.candidate,*row,s.draft)) {++outputs;output_values.insert(s.draft.excluded.contains(id)?2:1);}
    if(row->status!=application::LottieStatus::raster_fallback)continue;
    ++rasters;const auto chosen=s.draft.raster_density.find(id);densities.insert(chosen==s.draft.raster_density.end()?1:chosen->second);
  }
  s.choices_row->setVisible(!output_values.empty() || !densities.empty());
  // One value selects it; differing values show Mixed until a choice applies to all of them.
  const auto show=[&](QComboBox* combo,const std::set<int>& values) {
    const QSignalBlocker block(combo);
    if(const int mixed=combo->findData(0);mixed>=0)combo->removeItem(mixed);
    if(values.size()==1)combo->setCurrentIndex(combo->findData(*values.begin()));
    else if(values.size()>1) {combo->insertItem(0,QStringLiteral("Mixed"),0);combo->setCurrentIndex(0);}
    combo->setEnabled(!s.busy);
  };
  s.output_choice->parentWidget()->setVisible(!output_values.empty());show(s.output_choice,output_values);
  s.output_choice->setToolTip(QStringLiteral("Excluded rows and their descendants are left out of the exported animation. Generators, masks and references "
      "that consume them still read them, so their own output is unchanged.\nApplies to %1 of %2 selected rows.").arg(qulonglong(outputs)).arg(qulonglong(selected)));
  s.density_choice->setVisible(!densities.empty());show(s.raster_density,densities);
  s.raster_density->setToolTip(QStringLiteral("Pixels per output pixel of the effect raster: higher stays sharp when players scale up and adds PNG bytes.\n"
      "Applies to %1 of %2 selected rows; the others are not raster fallbacks.").arg(qulonglong(rasters)).arg(qulonglong(selected)));
}
// One recipe step for every eligible selected row; the output recipe never edits the document.
void LottieExportWindow::apply_raster_density(int density) {
  auto& s=*state_;if(!s.candidate || s.busy)return;
  auto next=s.draft;
  for(const auto* item:s.report->selectedItems()) {
    const auto id=item->data(0,Qt::UserRole).toString().toStdString();
    const auto row=std::ranges::find(s.candidate->rows,id,&application::LottieRow::id);
    if(row==s.candidate->rows.end() || row->status!=application::LottieStatus::raster_fallback)continue;
    if(density==1)next.raster_density.erase(id);else next.raster_density[id]=density;
  }
  if(next.same_draft(s.draft)) {refresh_row_choices();return;}
  s.undo.push_back(s.draft);s.redo.clear();s.draft=std::move(next);
  sync_recipes();refresh_actions();analyze();refresh_row_choices();
}
void LottieExportWindow::apply_output_choice(bool excluded) {
  auto& s=*state_;if(!s.candidate || s.busy)return;
  auto next=s.draft;
  for(const auto* item:s.report->selectedItems()) {
    const auto id=item->data(0,Qt::UserRole).toString().toStdString();
    const auto row=std::ranges::find(s.candidate->rows,id,&application::LottieRow::id);
    if(row==s.candidate->rows.end() || !excludable(*s.candidate,*row,s.draft))continue;
    if(excluded)next.excluded.insert(id);else next.excluded.erase(id);
  }
  if(next.same_draft(s.draft)) {refresh_row_choices();return;}
  s.undo.push_back(s.draft);s.redo.clear();s.draft=std::move(next);
  sync_recipes();refresh_actions();analyze();refresh_row_choices();
}
void LottieExportWindow::details() {
  auto& s=*state_;s.locate_button->setEnabled(false);s.preview_conversion->setEnabled(false);refresh_row_choices();
  const auto* item=s.report->currentItem();
  if(!item || !s.candidate) {
    s.detail_name->setText(QStringLiteral("Select a contribution"));s.detail_icon->clear();s.detail_icon->setProperty("lottieSourceIcon",QVariant{});s.detail_status->hide();s.breadcrumb->clear();
    s.reason_title->setText(QStringLiteral("Inspect your export"));s.reason->setText(QStringLiteral("Select an object in the hierarchy or breakdown to see its representation, diagnostics and measured cost."));
    for(auto* value:s.impact_values)value->setText(QStringLiteral("—"));for(auto* value:s.cost_values)value->setText(QStringLiteral("—"));
    s.advice->hide();s.source_info->clear();return;
  }
  const auto id=item->data(0,Qt::UserRole).toString().toStdString();
  for(const auto& row:s.candidate->rows)if(row.id==id) {
    std::unordered_map<std::string,const LottieRow*> rows;
    for(const auto& value:s.candidate->rows)rows.emplace(value.id,&value);
    std::size_t subtree=row.bytes.total();
    for(const auto& child:s.candidate->rows)if(child.id!=row.id) {
      auto p=child.parent;std::size_t steps{};
      while(!p.empty() && steps++<128) {
        if(p==row.id) { subtree+=child.bytes.total();break; }
        const auto found=rows.find(p);if(found==rows.end())break;p=found->second->parent;
      }
    }
    s.detail_name->setText(QString::fromStdString(row.name));
    const auto source_icon=lottie_ui::source_icon(s.editor.session.document(),row,{36,36},devicePixelRatioF());
    s.detail_icon->setProperty("lottieSourceIcon",source_icon);s.detail_icon->setPixmap(source_icon.pixmap({36,36}));
    s.detail_status->setText(lottie_ui::status_text(row));s.detail_status->show();
    lottie_ui::set_status_label_color(*s.detail_status,row.status,true);
    s.breadcrumb->setText(breadcrumb(row,rows,QString::fromStdString(s.candidate->name)));
    s.reason_title->setText(row.status==application::LottieStatus::blocked?QStringLiteral("Export blocked"):
        row.status==application::LottieStatus::vector_conversion?(row.stored_keys?QStringLiteral("Animated vector conversion"):QStringLiteral("Static vector conversion")):
        row.status==application::LottieStatus::raster_fallback?QStringLiteral("Raster fallback"):
        row.excluded?QStringLiteral("Excluded from output"):
        row.status==application::LottieStatus::not_in_output?QStringLiteral("Not part of the output"):QStringLiteral("Native Lottie representation"));
    s.reason->setText(QString::fromStdString(row.reason));
    const bool measured=s.candidate->exportable();
    const QStringList values{measured?lottie_ui::byte_text(row.bytes.total()):QStringLiteral("Not measured"),
        measured?lottie_ui::byte_text(subtree):QStringLiteral("—"),QString::number(qulonglong(row.paths)),QString::number(qulonglong(row.stored_keys)),
        QString::number(qulonglong(s.candidate->evaluated_samples)),QStringLiteral("%1 fps").arg(s.candidate->fps),QString::number(s.candidate->source_revision)};
    for(int i=0;i<values.size();++i)s.impact_values[std::size_t(i)]->setText(values[i]);
    s.impact_values[0]->setToolTip(QStringLiteral("%1 exact bytes").arg(qulonglong(row.bytes.total())));
    s.impact_values[1]->setToolTip(QStringLiteral("Includes this row and its descendants; do not add this subtotal to other row costs."));
    s.impact_values[4]->setToolTip(QStringLiteral("Final geometry evaluations: %1\nScalar curve probes: %2\nMaximum relative curve probe error: %3%\nColor probes: %4\nMaximum OKLab / RGB probe error: %5 / %6")
        .arg(qulonglong(s.candidate->evaluated_samples)).arg(qulonglong(s.candidate->scalar_samples)).arg(s.candidate->curve_probe_error*100,0,'g',4)
        .arg(qulonglong(s.candidate->color_samples)).arg(s.candidate->color_probe_error,0,'g',4).arg(s.candidate->color_channel_probe_error,0,'g',4));
    const std::array costs{row.bytes.geometry,row.bytes.transforms,row.bytes.styles,row.bytes.metadata,row.bytes.assets};
    for(std::size_t i=0;i<costs.size();++i)s.cost_values[i]->setText(measured?QStringLiteral("%1 B").arg(qulonglong(costs[i])):QStringLiteral("—"));
    s.advice->setVisible(row.status==application::LottieStatus::blocked || row.status==application::LottieStatus::vector_conversion ||
        row.status==application::LottieStatus::raster_fallback);
    s.advice->setText(row.status==application::LottieStatus::blocked?
        QStringLiteral("Locate this source to review the unsupported contribution, or set Output to Excluded when the export does not need it. Save report retains the diagnostic."):
        row.status==application::LottieStatus::raster_fallback?
        QStringLiteral("This contribution ships as pixels, so it softens when players scale it up. A higher Raster resolution stays sharper and adds PNG bytes; your source remains editable."):
        row.stored_keys?QStringLiteral("Animation uses reusable paths and bounded property curves. Preview the conversion; your source remains editable."):
        QStringLiteral("Evaluated geometry is stored as static paths. Preview the conversion in the full artboard; your source remains editable."));
    s.source_info->setText(row.source.text().empty()?QStringLiteral("Shared output bookkeeping"):
        QStringLiteral("Source: %1").arg(QString::fromStdString(row.source.text())));
    s.source_info->setToolTip(QStringLiteral("Whole-artboard candidate. Preview conversion highlights this source while retaining compositing context."));
    s.locate_button->setEnabled(s.editor.session.document().contains_node(row.source));
    s.preview_conversion->setEnabled(!s.busy && s.candidate->exportable() && !row.source.text().empty());return;
  }
}
} // namespace vecto::ui::windows
