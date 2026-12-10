#include "collapsible_attribute_section.hpp"

#include <algorithm>

namespace vecto::ui::windows {
namespace {
std::vector<CollapsibleAttributeSection*>& live_sections() {
  static std::vector<CollapsibleAttributeSection*> sections;
  return sections;
}
}  // namespace

const std::vector<CollapsibleAttributeSection*>& CollapsibleAttributeSection::live() noexcept {
  return live_sections();
}

CollapsibleAttributeSection::~CollapsibleAttributeSection() {
  std::erase(live_sections(), this);
}

CollapsibleAttributeSection::CollapsibleAttributeSection(QString title,QWidget* content,QWidget* parent,bool fill_available_height,
                                                         bool show_divider)
  : CollapsibleAttributeSection(std::move(title),[content](QWidget*) {return content;},parent,fill_available_height,show_divider) {}

CollapsibleAttributeSection::CollapsibleAttributeSection(QString title,const std::function<QWidget*(QWidget*)>& make_content,
                                                         QWidget* parent,bool fill_available_height,bool show_divider)
  : QWidget(parent),section_key_(title),content_(make_content(this)) {
  live_sections().push_back(this);
  setObjectName("attributeSection");setProperty("attributeSectionKey",section_key_);
  auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(3);layout->setAlignment(Qt::AlignTop);
  if(show_divider)layout->addWidget(new AttributeSectionDivider(this));
  header_=new QHBoxLayout;header_->setContentsMargins(0,0,0,0);layout->addLayout(header_);
  toggle_=new QToolButton(this);toggle_->setObjectName("attributeSectionHeader");toggle_->setText(title.toUpper());
  toggle_->setCheckable(true);toggle_->setChecked(true);toggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  toggle_->setArrowType(Qt::NoArrow);toggle_->setIcon(ui_icon(u"chevron-down",{16,16},"#BEBFC3"));toggle_->setIconSize({16,16});
  toggle_->setAccessibleName(section_key_+" collapsible group");header_->addWidget(toggle_,0,Qt::AlignLeft);header_->addStretch(1);
  if(content_->parentWidget()!=this)content_->setParent(this);
  if(fill_available_height)layout->setAlignment({});else constrain_property_content(content_);
  if(fill_available_height||qobject_cast<QAbstractScrollArea*>(content_))layout->addWidget(content_,1);
  else{layout->addWidget(content_,0,Qt::AlignTop);layout->addStretch(1);}
  connect(toggle_,&QToolButton::toggled,this,[this](bool expanded){
    content_->setVisible(expanded);toggle_->setIcon(ui_icon(expanded?u"chevron-down":u"chevron-right",{16,16},"#BEBFC3",devicePixelRatioF()));updateGeometry();
  });
}

bool CollapsibleAttributeSection::expanded() const noexcept {return toggle_->isChecked();}

const QString& CollapsibleAttributeSection::sectionKey() const noexcept {return section_key_;}

void CollapsibleAttributeSection::setExpanded(bool expanded) {toggle_->setChecked(expanded);}

bool CollapsibleAttributeSection::defaultExpanded() const noexcept {return default_expanded_;}

void CollapsibleAttributeSection::setDefaultExpanded(bool expanded) {default_expanded_=expanded;setExpanded(expanded);}

void CollapsibleAttributeSection::setHeaderWidget(QWidget* widget) {header_->addWidget(widget);}

AttributeGroup add_attribute_group(QVBoxLayout* parent, const QString& title, QWidget* owner) {
  auto* body=new QWidget(owner);
  auto* column=new QVBoxLayout(body);column->setContentsMargins(0,0,0,0);column->setSpacing(4);
  auto* section=new CollapsibleAttributeSection(title,body,owner);
  // Groups keep their content height; spare panel height stays below them.
  section->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Maximum);
  parent->addWidget(section);
  return {section,column};
}

}  // namespace vecto::ui::windows
