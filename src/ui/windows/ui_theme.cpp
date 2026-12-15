#include "ui_theme.hpp"
#include "ui_theme_store.hpp"
#include "animation_field_surface.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

QString attribute_divider_theme() {
  return neutral_theme_style(QStringLiteral(
      "QFrame#attributeSectionDivider,QFrame#quickToolbarDivider{background:transparent;border:0;"
      "border-top:1px solid #16191D;border-bottom:1px solid #323539;border-radius:0;}"));
}

QString render_settings_theme() {
  return neutral_theme_style(QStringLiteral(
      "QTabWidget[renderSettingsTabs='true']::pane{border:0;background:transparent;}"
      "QTabBar[renderSettingsTabs='true']{background:transparent;border-bottom:1px solid #3A3A3A;}"
      "QTabBar[renderSettingsTabs='true']::tab{background:transparent;color:#BEBFC3;border:0;"
      "border-bottom:3px solid transparent;padding:10px 20px;}"
      "QTabBar[renderSettingsTabs='true']::tab:selected{color:#EEEEEE;border-bottom-color:#FFA333;}"
      "QTabBar[renderSettingsTabs='true']::tab:hover{background:#292929;}"
      "QGroupBox[renderSettingsGroup='true']{background:transparent;border:1px solid #3A3A3A;border-radius:5px;margin:0;}"
      "QGroupBox[renderSettingsGroup='true']::title{subcontrol-origin:margin;subcontrol-position:top left;"
      "left:16px;top:14px;color:#BEBFC3;font-weight:600;}"));
}

QString standard_scrollbar_theme() {
  return QStringLiteral(
      "QScrollBar:vertical{background:#000000;border:0;border-radius:5px;"
      "width:10px;margin:0;}"
      "QScrollBar:horizontal{background:#000000;border:0;border-radius:5px;"
      "height:10px;margin:0;}"
      "QScrollBar::handle:vertical{background:#656565;border:0;border-radius:5px;"
      "min-height:28px;}"
      "QScrollBar::handle:horizontal{background:#656565;border:0;border-radius:5px;"
      "min-width:28px;}"
      "QScrollBar::handle:hover,QScrollBar::handle:pressed{background:#656565;}"
      "QScrollBar::add-line,QScrollBar::sub-line{background:transparent;border:0;"
      "width:0;height:0;}"
      "QScrollBar::add-page,QScrollBar::sub-page{background:transparent;border:0;}");
}

QString thin_appearance_scrollbar_theme() {
  return QStringLiteral(
      "QScrollBar:vertical{background:#000000;border:0;border-radius:3px;"
      "width:6px;margin:0;}"
      "QScrollBar:horizontal{background:#000000;border:0;border-radius:3px;"
      "height:6px;margin:0;}"
      "QScrollBar::handle:vertical{background:#656565;border:0;border-radius:3px;"
      "min-height:28px;}"
      "QScrollBar::handle:horizontal{background:#656565;border:0;border-radius:3px;"
      "min-width:28px;}"
      "QScrollBar::handle:hover,QScrollBar::handle:pressed{background:#656565;}"
      "QScrollBar::add-line,QScrollBar::sub-line{background:transparent;border:0;"
      "width:0;height:0;}"
      "QScrollBar::add-page,QScrollBar::sub-page{background:transparent;border:0;}");
}

void install_scrollbar_hover_cursors(QWidget& root) {
  for (auto* scrollbar : root.findChildren<QScrollBar*>())
    scrollbar->setCursor(system_cursor(Qt::OpenHandCursor));
}

QPalette product_palette() {
  if (ui_theme() == UiTheme::Custom) return widget_theme_palette(active_custom_ui_theme().palette);
  static const QPalette platform_palette;
  QPalette palette = platform_palette;
  for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
    palette.setColor(group, QPalette::Window, neutral_theme_color(QColor("#1D2024")));
    palette.setColor(group, QPalette::Base, neutral_theme_color(QColor("#191A18")));
    palette.setColor(group, QPalette::AlternateBase, neutral_theme_color(QColor("#1E2125")));
    palette.setColor(group, QPalette::Button, neutral_theme_color(QColor("#191A18")));
    palette.setColor(group, QPalette::Highlight, theme_color(QColor("#443628")));
    palette.setColor(group, QPalette::HighlightedText, theme_color(QColor("#EEEEEE")));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
      palette.setColor(group, role, theme_color(QColor(group == QPalette::Disabled ? "#666666" : "#CCCCCC")));
    if (ui_theme() != UiTheme::Dark) {
      palette.setColor(group, QPalette::ToolTipBase, neutral_theme_color(QColor("#242424")));
      palette.setColor(group, QPalette::ToolTipText, theme_color(QColor("#EEEEEE")));
      palette.setColor(group, QPalette::PlaceholderText, theme_color(QColor("#999999")));
      palette.setColor(group, QPalette::Link, theme_color(QColor("#DFAD78")));
      palette.setColor(group, QPalette::Accent, theme_color(QColor("#DFAD78")));
    }
  }
  return palette;
}

QString product_theme() {
  const auto key_color = animation_key_color(255);
  // Flat fills sampled from the supplied 1586 x 992 reference PNG, rather than
  // approximated from a preview: gutter (1068,103), header (958,5), panel
  // (1505,105), toolbar (309,44), rail (18,510), selection (175,141).
  // Apply the requested 85% desaturation, preserving orange/amber RGB values.
  // Combo boxes and text-menu dropdowns share one appearance and state palette.
  return neutral_theme_style(QStringLiteral(
      "QWidget{background:#1D2024;color:#CCCCCC;font-family:'Segoe UI';font-size:12px;}"
      "QFrame{border:0;}"
      "QFrame#fcurveToolbarDivider{background:transparent;border-left:1px solid #16191D;"
      "border-right:1px solid #323539;border-radius:0;}"
      "QLineEdit,QPlainTextEdit,QDoubleSpinBox,QTreeWidget{background:#191A18;"
      "color:#CCCCCC;border:1px solid #3A3A3A;border-radius:6px;padding:4px;}"
      "QLineEdit#creationMenuSearch{margin-bottom:2px;}"
      "QPushButton,QToolButton{background:#1F2326;color:#CCCCCC;border:1px solid #323539;"
      "border-radius:4px;padding:4px;min-height:20px;}"
      // Qt defaults menu indicators to the bottom-right; center every popup
      // button here so new controls inherit the same dropdown alignment.
      "QPushButton::menu-indicator,QToolButton::menu-indicator{"
      "subcontrol-origin:padding;subcontrol-position:center right;}"
      "QToolButton[lucideMenuButton='true']::menu-indicator{image:none;width:0;height:0;}"
      "QToolButton:hover{background:#323539;border-color:#323539;}"
      "QToolButton:pressed{background:#3B3126;}"
      // A line edit's clear and action buttons are anchored at its top, so the
      // button minimum height and padding above would push their icons below the
      // center line (search fields in menus and panels alike).
      "QLineEdit QToolButton{min-height:0;padding:0;border:0;background:transparent;}"
      // Swatches Solid | Gradient: two text toggles joined into one group.
      "QWidget#SwatchKindFilter QToolButton{padding:0 8px;}"
      "QWidget#SwatchKindFilter QToolButton#SwatchKindSolid{border-top-right-radius:0;border-bottom-right-radius:0;}"
      "QWidget#SwatchKindFilter QToolButton#SwatchKindGradient{border-top-left-radius:0;border-bottom-left-radius:0;"
      "border-left:0;}"
      "QWidget#ParticleBirthRateButtons QToolButton{background:#191A18;"
      "border-color:#3A3A3A;padding:0;}"
      "QWidget#ParticleBirthRateButtons QToolButton:hover{background:#323539;}"
      "QWidget#ParticleBirthRateButtons QToolButton:pressed{background:#3B3126;}"
      "QWidget#ParticleBirthRateButtons QToolButton:focus{background:#343631;}"
      "QWidget#ParticleBirthRateButtons QToolButton:disabled{color:#666666;background:#191A18;border-color:#303030;}"
      // Active toggles use the theme's selection fill, independently of its accents.
      "QToolButton:checked,QToolButton:checked:focus{background:palette(highlight);}"
      // One 34 px outer height (32 px content + borders) for authored inputs,
      // whether their panel uses explicit geometry or Qt layouts.
      "QDoubleSpinBox[scrubbableNumeric='true']{"
      "min-height:32px;max-height:32px;padding-top:0;padding-bottom:0;}"
      "QPushButton#creationCategoryButton{min-height:22px;padding:4px 9px;"
      "font-weight:600;text-align:left;border-radius:6px;}"
      "QPushButton[iconButton='true']{padding:3px;background:transparent;border:0;border-radius:5px;}"
      "QPushButton:focus,QToolButton:focus,QLineEdit:focus,QPlainTextEdit:focus,QTextEdit:focus,QDoubleSpinBox:focus,QSpinBox:focus{"
      "background:#343631;}"
      "QPushButton:hover{background:#323539;border-color:#323539;}"
      "QPushButton:pressed{background:#3B3126;}"
      "QPushButton:checked{background:#3B3126;}"
      // Keep these after ordinary button states: a menu dropdown must retain
      // the combo-box face rather than pick up toolbar hover/pressed colors.
      "QComboBox,QToolButton[dropdownControl='true']{background:#191A18;color:#CCCCCC;"
      "border:1px solid #3A3A3A;border-radius:6px;min-height:32px;max-height:32px;padding:0 1px 0 9px;}"
      "QComboBox:focus,QToolButton[dropdownControl='true']:focus{background:#343631;}"
      "QToolButton:disabled,QComboBox:disabled,QToolButton[dropdownControl='true']:disabled{"
      "background:#191A18;color:#666666;border-color:#303030;}"
      "QComboBox::drop-down{background:transparent;border:0;width:26px;"
      "subcontrol-origin:padding;subcontrol-position:center right;}"
      "QComboBox::down-arrow{image:none;width:0;height:0;}"
      "QComboBox QAbstractItemView{background:#242424;color:#CCCCCC;selection-background-color:#493729;}"
      // Every combo box carries this chrome: shared rules avoid a stylesheet style per widget.
      "#vectoComboChevron{background:transparent;border:0;padding:0;}"
      "QToolButton#dropdownScrollUp,QToolButton#dropdownScrollDown{"
      "background:transparent;border:0;border-radius:0;padding:0;min-height:24px;max-height:24px;}"
      "QListWidget#SettingsSections{background:#191A18;border:0;border-radius:6px;outline:0;padding:6px;}"
      "QListWidget#SettingsSections::item{padding:9px 10px;border:0;border-radius:4px;}"
      "QListWidget#SettingsSections::item:selected{background:#493729;color:#EEEEEE;}"
      "QListWidget#SettingsSections::item:selected:focus{background:#5A4433;}"
      "QLabel#SettingsHeading{font-size:20px;font-weight:600;color:#EEEEEE;}"
      "QLabel#SettingsHelp,QLabel#SettingsStatus{color:#AAAAAA;}"
      "QFrame#GradientToolContext,QFrame#PointCloudToolContext,QFrame#PencilCleanupContext,QFrame#PaintFieldToolContext,"
      "QFrame#PenPointContext,QFrame#TweenContext,QFrame#MaskQuickContext,QFrame#SpectralRefractionQuickContext{background:#20211F;"
      "border:1px solid #484A45;border-radius:7px;padding:0;}"
      "QFrame#GradientToolContext QLabel,QFrame#PointCloudToolContext QLabel,QFrame#PencilCleanupContext QLabel,"
      "QFrame#PaintFieldToolContext QLabel,"
      "QFrame#PenPointContext QLabel,QFrame#TweenContext QLabel,QFrame#MaskQuickContext QLabel,QFrame#SpectralRefractionQuickContext QLabel{"
      "background:transparent;color:#BFC1BA;font-weight:600;padding-left:8px;}"
      "QFrame#SnappingControl{background:#191A18;border:1px solid #3A3A3A;"
      "border-radius:7px;}"
      "QFrame#SnappingControl:hover{background:#252622;border-color:#555650;}"
      "QFrame#SnappingControl[snapEnabled='true'],"
      "QFrame#SnappingControl[snapEnabled='true']:hover{background:palette(highlight);}"
      "QToolButton#SnappingToggle,QToolButton#SnappingMenuButton{background:transparent;"
      "color:#D9DBD4;border:0;padding:2px;}"
      "QToolButton#SnappingToggle{border-radius:6px 0 0 6px;}"
      "QToolButton#SnappingMenuButton{border-left:1px solid #3A3A3A;"
      "border-radius:0 6px 6px 0;}"
      "QToolButton#SnappingToggle:hover,QToolButton#SnappingMenuButton:hover{"
      "background:transparent;}"
      "QFrame#AlignmentControl{background:#191A18;border:1px solid #3A3A3A;"
      "border-radius:7px;}"
      "QFrame#AlignmentControl[menuOpen='true']{background:#252622;}"
      "QToolButton#AlignmentButton,QToolButton#AlignmentMenuButton{background:transparent;"
      "border:0;color:#D9DBD4;padding:0;}"
      "QToolButton#AlignmentButton{font-size:12px;padding:0 0 0 4px;}"
      "QToolButton#AlignmentMenuButton:hover,QToolButton#AlignmentButton:hover{"
      "background:transparent;color:#FFFFFF;}"
      "QToolButton#fontWeightMenu,QToolButton#fontWeightMenu:hover,"
      "QToolButton#fontWeightMenu:pressed,QToolButton#fontWeightMenu:disabled{"
      "background:transparent;border:0;padding:0;}"
      "QToolButton#AlignmentMenuButton:pressed,QToolButton#AlignmentButton:pressed{"
      "background:rgba(0,0,0,28);}"
      "QMenu#AlignmentMenu{background:#20211E;border:1px solid #484A45;"
      "border-radius:12px;padding:0;}"
      "QMenu#AlignmentMenu::item{padding:0;margin:0;background:transparent;}"
      "QMenu#AlignmentMenu::item:selected{background:transparent;}"
      "QWidget#AlignmentPanel,QWidget#AlignmentButtonGrid{background:#20211E;}"
      "QLabel#AlignmentSectionLabel{background:transparent;color:#8F918B;"
      "font-size:11px;font-weight:700;letter-spacing:1px;}"
      "QFrame#AlignmentSeparator{background:#393B37;border:0;}"
      "QPushButton#AlignmentPreviewButton,QPushButton[pivotChoice='true']{background:#1B1C1A;color:#B8BAB4;"
      "border:1px solid #30322E;border-radius:8px;font-size:12px;padding:5px 10px;}"
      "QPushButton#AlignmentPreviewButton:hover,QPushButton[pivotChoice='true']:hover{background:#3B3027;color:#F0A05B;}"
      "QPushButton#AlignmentPreviewButton:pressed,QPushButton[pivotChoice='true']:pressed{background:#4A382B;}"
      "QPushButton#AlignmentPreviewButton:disabled,QPushButton[pivotChoice='true']:disabled{background:#1D1E1C;color:#555752;"
      "border-color:#292A27;}"
      "QFrame#TransformControl,QFrame#PivotControl{background:#191A18;border:1px solid #3A3A3A;"
      "border-radius:7px;}"
      "QFrame#TransformControl[menuOpen='true'],QFrame#PivotControl[menuOpen='true']{background:#252622;}"
      "QToolButton#TransformButton,QToolButton#TransformMenuButton,"
      "QToolButton#PivotButton,QToolButton#PivotMenuButton{background:transparent;"
      "border:0;color:#D9DBD4;padding:0;}"
      "QToolButton#TransformButton,QToolButton#PivotButton{font-size:12px;padding:0 0 0 4px;}"
      "QToolButton#TransformMenuButton:hover,QToolButton#TransformButton:hover,"
      "QToolButton#PivotMenuButton:hover,QToolButton#PivotButton:hover{"
      "background:transparent;color:#FFFFFF;}"
      "QToolButton#TransformMenuButton:pressed,QToolButton#TransformButton:pressed,"
      "QToolButton#PivotMenuButton:pressed,QToolButton#PivotButton:pressed{"
      "background:rgba(0,0,0,28);}"
      "QToolButton#AlignmentButton:disabled,QToolButton#AlignmentMenuButton:disabled,"
      "QToolButton#TransformButton:disabled,QToolButton#TransformMenuButton:disabled,"
      "QToolButton#PivotButton:disabled,QToolButton#PivotMenuButton:disabled{"
      "background:transparent;color:#666666;}"
      "QMenu#TransformMenu,QMenu#PivotMenu{background:#20211E;border:1px solid #484A45;"
      "border-radius:12px;padding:0;}"
      "QMenu#TransformMenu::item,QMenu#PivotMenu::item{padding:0;margin:0;background:transparent;}"
      "QMenu#TransformMenu::item:selected,QMenu#PivotMenu::item:selected{background:transparent;}"
      "QWidget#TransformPanel,QWidget#TransformButtonGrid,QWidget#PivotPanel{background:#20211E;}"
      "QLabel#TransformSectionLabel,QLabel#PivotSectionLabel{background:transparent;color:#8F918B;"
      "font-size:11px;font-weight:700;letter-spacing:1px;}"
      "QFrame#TransformSeparator,QFrame#PivotSeparator{background:#393B37;border:0;}"
      "QPushButton[iconButton='true']:hover{background:#323539;border:0;border-radius:5px;}"
      "QPushButton[iconButton='true']:pressed{background:#3B3126;border:0;border-radius:5px;}"
      // State changes use fills, keeping the icon content box and layout fixed.
      "QPushButton[iconButton='true']:checked{"
      "background:#3B3126;border:0;border-radius:5px;}"
      "#timelineModeRail QPushButton{background:transparent;border:1px solid transparent;"
      "border-radius:5px;padding:3px;}"
      "#timelineModeRail QPushButton:hover{background:#2D2E2A;border:1px solid transparent;}"
      "#timelineModeRail QPushButton:pressed,#timelineModeRail QPushButton:checked{"
      "background:#3B3126;border:1px solid transparent;padding:3px;}"
      "#timelineModeRail QPushButton:focus{background:#343631;}"
      "QPushButton[toolRailButton='true'],QToolButton[toolRailButton='true']{"
      "background:transparent;border:0;border-radius:4px;padding:3px;}"
      // The rail's page buttons are thin strips; the layout reserves their height.
      "QPushButton[railPager='true']{min-height:0;padding:0;}"
      "QPushButton[toolRailButton='true']:hover,QToolButton[toolRailButton='true']:hover{"
      "background:#323539;border:0;border-radius:4px;}"
      "QPushButton[toolRailButton='true']:pressed,QPushButton[toolRailButton='true']:checked,"
      "QToolButton[toolRailButton='true']:pressed,QToolButton[toolRailButton='true']:checked{"
      "background:#4D3B24;border:0;border-radius:4px;}"
      "QPushButton:disabled,QLineEdit:disabled,QDoubleSpinBox:disabled{color:#666666;}"
      "QLineEdit,QDoubleSpinBox,QComboBox{selection-background-color:#6A4931;}"
      // Invalid entries (unknown output extension or filename token); red reads in every theme.
      "QLineEdit[invalidEntry='true'],QComboBox[invalidEntry='true']{border:1px solid #E5604F;}"
      "QDoubleSpinBox[scrubbableNumeric='true'],QWidget#ParticleBirthRateButtons QToolButton{font-size:10pt;color:#F4F4F4;}"
      "QDoubleSpinBox[scrubbableNumeric='true']{padding:0 7px 0 5px;}"
      "QDoubleSpinBox[scrubbableNumeric='true']:hover,QWidget#ParticleBirthRateButtons QToolButton:hover{color:#FFFFFF;}"
      // After the scrub field's own text color, so a disabled field's value dims too.
      "QDoubleSpinBox[scrubbableNumeric='true']:disabled,QWidget#ParticleBirthRateButtons QToolButton:disabled{color:#666666;}"
      "QDoubleSpinBox::up-button,QDoubleSpinBox::down-button{width:0;height:0;border:0;}"
      "QLabel[numericFieldLabel='true']{background:transparent;color:#A7A7A7;padding-left:2px;}"
      "QLabel[numericFieldLabel='true']:disabled{color:#666666;}"
      // Inspector row labels that dim with their control (a row inactive in the current state).
      "QLabel[dimsWithRow='true']:disabled{color:#666666;}"
      "QTreeWidget{background:#191C1F;alternate-background-color:#1E2125;"
      "border-color:#323539;outline:0;padding:3px;}"
      "QTreeWidget::item{min-height:24px;color:#C7C7C7;border-radius:4px;}"
      "QTreeWidget::item:hover{background:#1F2326;}"
      "QTreeWidget::item:selected{background:#443628;color:#CCCCCC;}"
      "QTreeWidget[hierarchyRows='true']{background:#191C1F;border:0;border-radius:4px;"
      "padding:4px 2px;}"
      "QTreeWidget[hierarchyRows='true']::item{min-height:42px;background:transparent;"
      "border:0;padding:0;}"
      "QTreeWidget[hierarchyRows='true']::item:hover,QTreeWidget[hierarchyRows='true']::item:selected{"
      "background:transparent;border:0;}"
      "QHeaderView::section{background:#1C1F23;color:#ADB0B6;border:0;"
      "border-bottom:1px solid #323539;padding:5px;}"
      // The top-left corner of tables with both headers draws as the header surface, not the
      // platform's light button.
      "QTableCornerButton::section{background:#1C1F23;border:0;border-bottom:1px solid #323539;}"
      "QTabWidget::pane{background:#1D2024;border:1px solid #323539;border-radius:4px;}"
      "QTabBar::tab{background:#1D1E1C;color:#8F8F8F;border:1px solid #303030;"
      "border-bottom:0;padding:7px 13px;}"
      "QTabBar::tab:hover{background:#252525;color:#B5B5B5;}"
      "QTabBar::tab:selected{background:#292929;color:#CCCCCC;border-color:#444444;}"
      "QTabBar#ProjectTabs{background:transparent;border:0;}"
      "QTabBar#ProjectTabs::tab{background:transparent;color:#666666;border:0;"
      "border-radius:5px;min-height:28px;max-height:28px;padding:0 12px;margin:0 3px;}"
      "QTabBar#ProjectTabs::tab:hover{background:#252525;color:#CCCCCC;}"
      "QTabBar#ProjectTabs::tab:selected{background:#111417;color:#FFFFFF;border:0;}"
      "QTabBar#ProjectTabs QToolButton#workspaceTabClose{border-radius:9px;min-height:18px;}"
      "QToolButton#workspaceTabClose{background:transparent;border:0;padding:0;border-radius:3px;}"
      "QToolButton#workspaceTabClose:hover,QToolButton#workspaceTabClose:focus{background:#323539;}"
      "QMainWindow#workspaceDocks,#workspaceViewport{background:#111417;border:0;}"
      "QDockWidget{background:#1D2024;border:1px solid #111417;border-radius:4px;}"
      // Shell surfaces keep a transparent 1 px border: their background fills it,
      // so only the 4 px gutters separate surfaces, while children stay inset
      // inside the rounded corners.
      "QWidget[workspacePanelContent='true']{border:1px solid transparent;border-top:0;"
      "border-bottom-left-radius:4px;border-bottom-right-radius:4px;}"
      "QMainWindow#workspaceDocks::separator{background:#111417;width:4px;height:4px;}"
      "QMainWindow#workspaceDocks::separator:hover{background:#323539;}"
      "QTabBar#workspacePanelHeader{background:#1C1F23;border:0;"
      "border-top-left-radius:4px;border-top-right-radius:4px;}"
      "QTabBar#workspacePanelHeader::tab{background:transparent;color:#ADB0B6;"
      "border:0;border-bottom:2px solid #323539;padding:7px 10px;}"
      "QTabBar#workspacePanelHeader::tab:hover{background:#1F2326;color:#FFFFFF;}"
      "QTabBar#workspacePanelHeader::tab:selected{background:#1C1F23;color:#FFFFFF;}"
      "QTabBar#workspacePanelHeader::tab:first{border-top-left-radius:4px;}"
      "QTabBar#workspacePanelHeader[workspaceTabs='true']::tab:selected{"
      "background:#1D2124;border-bottom-color:#FBAA2B;}"
      "QTabWidget#AttributeTabs::pane{border:0;}"
      "QTabBar#AttributeTabBar{background:transparent;border:0;}"
      "QStackedWidget#ClonerAttributePages,QStackedWidget#ColorPanelPages{background:#1D2024;border:0;}"
      "QTabBar#ClonerAttributeTabBar,QTabBar#ColorPanelTabBar{background:#1D2024;border:0;}"
      "QTabBar#AttributeTabBar::tab,QTabBar#ClonerAttributeTabBar::tab,QTabBar#ColorPanelTabBar::tab{"
      "background:#292c28;color:#aeb3ad;border:0;border-radius:4px;padding:4px 10px;margin-right:4px;}"
      "QTabBar#AttributeTabBar::tab,QTabBar#ClonerAttributeTabBar::tab,QTabBar#ColorPanelTabBar::tab{margin-top:5px;margin-bottom:5px;}"
      "QTabBar#AttributeTabBar::tab{padding:4px;margin-right:3px;margin-top:3px;margin-bottom:3px;}"
      "QTabBar#AttributeTabBar::tab:first,QTabBar#ClonerAttributeTabBar::tab:first{margin-left:5px;}"
      "QTabBar#AttributeTabBar::tab:last,QTabBar#ClonerAttributeTabBar::tab:last{margin-right:5px;}"
      "QTabBar#AttributeTabBar::tab:first{margin-left:0;}"
      "QTabBar#AttributeTabBar::tab:hover,QTabBar#ClonerAttributeTabBar::tab:hover,QTabBar#ColorPanelTabBar::tab:hover{"
      "background:#3d4039;}"
      "QTabBar#AttributeTabBar::tab:selected,QTabBar#ClonerAttributeTabBar::tab:selected,QTabBar#ColorPanelTabBar::tab:selected{"
      "background:#56564c;color:#f0e3cc;}"
      "QToolButton#attributeSectionHeader{background:transparent;color:#BEBFC3;border:0;"
      "border-radius:0;padding:4px 3px;text-align:left;font-size:11px;font-weight:600;}"
      "QToolButton#attributeSectionHeader:hover{background:transparent;color:#FFFFFF;}"
      "QToolButton#attributeSectionHeader:focus{background:#1F2326;}"
      "QMenuBar{background:#1C1F23;color:#BEBFC3;}"
      "QMenuBar::item:selected:enabled{background:#323539;}"
      "QMenuBar::item:disabled{color:#666666;background:transparent;}"
      "QMenu{background:#1D2024;color:#CCCCCC;border:1px solid #323539;padding:5px;}"
      "QMenu::item{padding:6px 28px 6px 8px;border-radius:4px;}"
      "QMenu::item:selected:enabled{background:#3B3126;}"
      "QMenu::item:disabled{color:#666666;background:transparent;}"
      "QMenu::separator{height:1px;background:#323539;margin:4px 8px;}"
      "QToolTip{background:#2A2A2A;color:#CCCCCC;border:1px solid #444444;padding:4px 8px;}"
      "QToolTip[vectoAttributeHelp=\"true\"]{padding:0px;}"
      "#vectoProductShell{background:#111417;}"
      "#toolRail{background:#1F2226;border:0;border-bottom-left-radius:4px;border-bottom-right-radius:4px;}"
      "#toolRail[railHorizontal='true']{border-bottom-left-radius:0;border-top-right-radius:4px;}"
      "QFrame#creationToolbar{background:#1F2226;border:0;border-top-right-radius:4px;"
      "border-bottom-right-radius:4px;}"
      "QDockWidget[workspaceToolbar='true']{background:transparent;border:0;}"
      "#rightDock{background:#1C1F23;border:0;border-radius:4px;}"
      "#header{background:#1C1F23;border:0;border-radius:4px;margin:0;padding:0;}"
      // One rounded status surface; its strips stay transparent over it.
      "QWidget#StatusBar{background:#1D2024;border:1px solid transparent;border-radius:4px;}"
      "QWidget#StatusBar>QWidget{background:transparent;}"
      "#contextToolbar,QFrame#contextToolbarActions{background:#1F2326;border:1px solid transparent;"
      "border-radius:4px;margin:0;padding:0;}"
      "#contextToolbar QFrame#PaintFieldToolContext{background:transparent;border:0;}"
      // Toolbar dropdown groups: square joins, one shared divider.
      "#contextToolbarActions [actionSegment='first'],#creationToolbar [actionSegment='first']{"
      "border-top-right-radius:0;border-bottom-right-radius:0;}"
      "#contextToolbarActions [actionSegment='middle'],#creationToolbar [actionSegment='middle']{"
      "border-radius:0;border-left:0;}"
      "#contextToolbarActions [actionSegment='last'],#creationToolbar [actionSegment='last']{"
      "border-top-left-radius:0;border-bottom-left-radius:0;"
      "border-left:0;}"
      "QToolButton#BooleanMenuButton,QToolButton#ConvertMenuButton,QToolButton#CreateMaskButton,QToolButton#PerspectivePlaneButton{background:#191A18;border:1px solid #3A3A3A;"
      "border-radius:7px;color:#D9DBD4;padding:0 5px;}"
      // fit_dropdown_button() sizes these to this padding.
      "QToolButton#BooleanMenuButton,QToolButton#ConvertMenuButton,QToolButton#PerspectivePlaneButton{"
      "font-size:12px;padding:0 7px 0 9px;}"
      "QToolButton#BooleanMenuButton:hover,QToolButton#ConvertMenuButton:hover,QToolButton#CreateMaskButton:hover,QToolButton#PerspectivePlaneButton:hover{background:#252622;color:#FFFFFF;}"
      "QToolButton#BooleanMenuButton:disabled,QToolButton#ConvertMenuButton:disabled,QToolButton#CreateMaskButton:disabled,QToolButton#PerspectivePlaneButton:disabled{color:#666666;}"
      "#header>QLabel{background:transparent;}"
      "#header>QLineEdit{background:#191C1F;border-color:#323539;border-radius:4px;}"
      "#textContextToolbarControls,#shapeBuilderContext{background:transparent;}"
      "#shapeBuilderLabel{color:#D9DBD4;font-size:13px;font-weight:600;}"
      "#shapeBuilderSummary{color:#858780;font-size:11px;padding-left:10px;}"
      "#shapeBuilderContext QPushButton{border-radius:0;border:1px solid #3A3A3A;"
      "background:#191A18;color:#969891;padding:4px 10px;}"
      "#shapeBuilderContext QPushButton:first-child{border-radius:7px 0 0 7px;}"
      "#shapeBuilderContext QPushButton:last-child{border-radius:0 7px 7px 0;}"
      "#shapeBuilderContext QPushButton:hover{background:#252622;color:#D9DBD4;}"
      "#shapeBuilderContext QPushButton:checked{background:#3B3027;color:#F3A65A;}"
      "QToolButton[colorTargetButton='true']:checked{background:#3B3027;color:#F3A65A;border:1px solid #E08A2C;}"
      "#booleanQuickActions{background:#1B1C1A;border:0;border-radius:0;}"
      "#booleanQuickActions QPushButton{background:#1B1C1A;color:#B8BAB4;"
      "border:1px solid #32332F;border-left:0;border-radius:0;padding:0 7px;"
      "min-height:30px;max-height:30px;}"
      "#booleanQuickActions #BooleanQuickUnite{border-left:1px solid #32332F;}"
      "#booleanQuickActions QPushButton:hover{background:#28251F;color:#F3A65A;}"
      "#booleanQuickActions QPushButton:pressed{background:#3B3027;color:#F3A65A;}"
      "#booleanQuickActions QPushButton:focus{background:#343631;}"
      "#rightDockResizeHandle{background:transparent;border:0;}"
      "#objectAttributesSplitter{background:transparent;border:0;}"
      "#objectAttributesSplitter:hover{background:#2E2924;border-top:1px solid #D48643;}"
      "#timeline{background:#1E2125;border:1px solid transparent;border-radius:4px;}"
      "#timelinePanel,#timelineTransport,#timelineTransport>QWidget,#timelineModeRail{background:#1E2125;}"
      "#timelineTransport QLabel,#timelineKeyGroups{background:transparent;}"
      "#timelineTransport QPushButton,#timelineTransport QToolButton,"
      "#timelineTransport QComboBox,#timelineTransport QDoubleSpinBox{"
      "min-height:24px;max-height:24px;padding-top:4px;padding-bottom:4px;}"
      "#timelineTransport QPushButton[iconButton='true']{min-height:26px;max-height:26px;}"
      "#timelineTransport QDoubleSpinBox QLineEdit{background:transparent;border:0;padding:0;}"
      "QDoubleSpinBox#xsheetCellField{border:0;background:transparent;min-height:0;padding:0 2px;font-size:11px;}"
      "QDoubleSpinBox#xsheetCellField QLineEdit{background:transparent;border:0;padding:0;}"
      "QLineEdit#xsheetNoteEditor{border:0;border-radius:0;min-height:0;padding:0 3px;}"
      "#xsheetSelectionBar QToolButton,#timelineKeySelectionBar QToolButton{border:0;border-radius:3px;background:transparent;padding:0;min-height:0;min-width:0;}"
      "#xsheetSelectionBar QToolButton:hover,#timelineKeySelectionBar QToolButton:hover{background:#2E3238;}"
      "#xsheetSelectionBar QToolButton:pressed,#timelineKeySelectionBar QToolButton:pressed{background:#3D434C;}"
      "#timelineEditorBody,#timelineTrackPanel{background:#15191C;}"
      // No vertical tree padding: track rows must share the dope-sheet key rows' scene y.
      "#timelineTrackTree{background:#191C1F;border:0;border-radius:4px;padding:0 3px;}"
      "QTableView#timelineKeyArea{background:#15191C;alternate-background-color:#191C1F;"
      "border:0;gridline-color:#323539;}"
      "QSlider::groove:horizontal{height:4px;background:#3B3C38;border:0;border-radius:2px;}"
      "QSlider::sub-page:horizontal{background:#8F6745;border-radius:2px;}"
      "QSlider::handle:horizontal{width:13px;margin:-5px 0;background:#DCA46F;border:0;border-radius:6px;}"
      "QSlider::handle:horizontal:hover,QSlider::handle:horizontal:focus{background:#F3BD85;}"
      "QSlider::handle:horizontal:disabled{background:#69645E;}"
      "QDialog#motionBakeDialog QPushButton{min-height:28px;min-width:84px;padding:4px 14px;"
      "background:#323539;color:#EEEEEE;border:1px solid #777777;border-radius:5px;}"
      "QDialog#motionBakeDialog QPushButton:hover,QDialog#motionBakeDialog QPushButton:focus{background:#454545;}"
      "QDialog#motionBakeDialog QPushButton:pressed{background:#3B3126;}"
      "QDialog#motionBakeDialog QPushButton#motionBakeApply{background:#493322;color:#F0C397;border-color:#A67C52;}"
      "QDialog#motionBakeDialog QPushButton#motionBakeApply:hover,"
      "QDialog#motionBakeDialog QPushButton#motionBakeApply:focus{background:#59402B;}"
      "QDialog#motionBakeDialog QPushButton#motionBakeApply:pressed{background:#65462B;}"
      "QDialog#motionBakeDialog QPushButton:disabled,QDialog#motionBakeDialog QPushButton#motionBakeApply:disabled{"
      "background:#292929;color:#999999;border-color:#555555;}"
      "QPushButton#motionPresetApply{background:#493322;color:#F0C397;border-radius:5px;}"
      "QPushButton#motionPresetApply:hover,QPushButton#motionPresetApply:focus{background:#59402B;}"
      "QPushButton#motionPresetApply:pressed{background:#65462B;}"
      "QPushButton#motionPresetApply:disabled{background:#2C2924;border-color:#514537;color:#817464;}"
      "QPushButton#motionPanelRemove{background:#422929;border:1px solid #704442;border-radius:5px;padding:0;}"
      "QPushButton#motionPanelRemove:hover,QPushButton#motionPanelRemove:focus{background:#543130;}"
      "QPushButton#motionPanelRemove:pressed{background:#653735;}"
      "QPushButton#motionPanelRemove:disabled{background:#2C2525;border-color:#483737;}"
      "#timelineTransport QPushButton[transformKeyGroup=true]:checked{"
      "background:#4A3525;color:#F2A45D;}"
      // Setup Mode shares the canvas border's fixed cyan in every theme.
      "QPushButton#rigSetupModeButton:checked{background:#173A4A;color:#7FD6F2;border:1px solid #2A9CC8;}"
      "#artboardLifecycleControls{background:#1D2024;}"
      "#artboardLifecycleControls QLabel{color:#ADB0B6;}"
      "QLabel[attributeGroupTitle='true'],#artboardLifecycleControls QLabel[attributeGroupTitle='true']{"
      "background:transparent;color:#BEBFC3;font-size:11px;font-weight:600;}"
      "#canvasTextEditor{background:rgba(255,255,255,12);color:#242424;"
      "border:1px solid #D48643;border-radius:2px;padding:2px;"
      "selection-background-color:#DCA46F;selection-color:#202020;}"
  )) + standard_scrollbar_theme() + attribute_divider_theme() +
      // RGB notation preserves semantic animation orange through palette compilation.
      // Layer row toggles fit a 24 px Timeline row, so they opt out of the shared button size.
      QStringLiteral("QToolButton[timelineLayerToggle=true]{min-height:0px;padding:0px;}") +
      QStringLiteral("#timelineTransport QPushButton[autoKeyActive=true],"
          "QToolButton[timelineLayerActive=true]{"
          "background:rgb(%1,%2,%3);color:rgb(29,29,29);"
          "border-color:rgb(%1,%2,%3);font-weight:600;}")
          .arg(key_color.red()).arg(key_color.green()).arg(key_color.blue());
}

}  // namespace vecto::ui::windows
