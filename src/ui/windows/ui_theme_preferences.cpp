#include "ui_theme.hpp"
#include "application_settings.hpp"
#include "ui_theme_store.hpp"

#include <QtCore/QEvent>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include <QtCore/QScopedValueRollback>
#include <QtCore/QVariant>
#include <QtWidgets/QApplication>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QAbstractScrollArea>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QStyle>
#include <QtWidgets/QTextEdit>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

constexpr auto preference_key = "interface/theme";
constexpr auto source_key = "_vectoThemeSource";
constexpr auto applied_key = "_vectoThemeApplied";
constexpr auto theme_key = "_vectoTheme";
constexpr auto control_key = "_vectoControlChrome";

bool control_chrome(const QWidget& widget) {
  // Qt creates tooltip labels separately from the control that owns the help.
  // Include both ordinary and structured popups in the shared borderless rules.
  if (widget.windowType() == Qt::ToolTip) return true;
  if (qobject_cast<const QAbstractButton*>(&widget) || qobject_cast<const QAbstractSpinBox*>(&widget) ||
      qobject_cast<const QComboBox*>(&widget) || qobject_cast<const QLineEdit*>(&widget) ||
      qobject_cast<const QPlainTextEdit*>(&widget) || qobject_cast<const QTextEdit*>(&widget) ||
      qobject_cast<const QMenu*>(&widget)) return true;
  // Composite toolbar controls and the playbar have their own outer frames.
  const auto name = widget.objectName();
  return name == QLatin1String("SnappingControl") || name == QLatin1String("AlignmentControl") ||
      name == QLatin1String("TransformControl") || name == QLatin1String("PivotControl") ||
      name == QLatin1String("GradientToolContext") ||
      name == QLatin1String("PencilCleanupContext") ||
      name == QLatin1String("PaintFieldToolContext") || name == QLatin1String("PrimitiveTwoColumnCatalog") ||
      name == QLatin1String("TweenContext") || name == QLatin1String("BlendModeTwoColumnPopup") ||
      name == QLatin1String("timeline") || name == QLatin1String("timelineTransport");
}

// Compile the palettes once. Switching the widget's selector and polishing that
// widget avoids Qt's recursive stylesheet replacement of hidden inspector trees.
// Built-in presets carry fixed rounding; Custom rules use custom_rounding.
QString compiled_style(const QString& source,
                       int custom_rounding = active_custom_ui_theme().palette.rounding) {
  static QHash<QString, QString> cache;
  const auto key = QString::number(custom_rounding) + u'|' + source;
  if (const auto found = cache.constFind(key); found != cache.cend()) return *found;
  auto rules = source;
  static const QRegularExpression comments(QStringLiteral("/\\*.*?\\*/"),
                                           QRegularExpression::DotMatchesEverythingOption);
  rules.remove(comments);
  if (!rules.contains(u'{')) rules = QStringLiteral("*{") + rules + u'}';
  QString result = rules;
  static const QRegularExpression blocks(QStringLiteral("([^{}]+)\\{([^{}]*)\\}"));
  static const QRegularExpression menu_surface(QStringLiteral(
      R"((^|[ >+~])(?:QMenu(?:#[\w-]+)?|QFrame#(?:PrimitiveTwoColumnCatalog|BlendModeTwoColumnPopup))$)"));
  static const QRegularExpression foreground(QStringLiteral(
      R"((?:^|;)\s*color\s*:\s*(#[0-9A-Fa-f]{6})\s*(?=;|$))"));
  for (int value = 1; value <= static_cast<int>(UiTheme::Custom); ++value) {
    const auto theme = static_cast<UiTheme>(value);
    const bool custom = theme == UiTheme::Custom;
    const auto filter = QStringLiteral("[_vectoTheme=\"%1\"]").arg(value);
    auto matches = blocks.globalMatch(rules);
    while (matches.hasNext()) {
      const auto match = matches.next();
      const auto foreground_match = foreground.match(match.captured(2));
      const QColor ink(foreground_match.captured(1));
      const bool accent_ink = ink.isValid() && ink.hslHue() >= 15 && ink.hslHue() <= 50 &&
          ink.hslSaturationF() >= .22f;
      QStringList selectors;
      QStringList control_selectors;
      QStringList menu_selectors;
      QStringList gutter_selectors;
      QStringList active_tab_selectors;
      QStringList ink_selectors;
      for (auto selector : match.captured(1).split(u',')) {
        selector = selector.trimmed();
        const bool is_menu_surface = menu_surface.match(selector).hasMatch();
        const bool is_gutter = selector == QLatin1String("QMainWindow#workspaceDocks") ||
            selector == QLatin1String("#workspaceViewport") ||
            selector == QLatin1String("#vectoProductShell") ||
            selector == QLatin1String("QMainWindow#workspaceDocks::separator") ||
            selector == QLatin1String("QDialog#OutputPanel") ||
            selector == QLatin1String("QSplitter#OutputColumns") ||
            selector == QLatin1String("QSplitter#OutputColumns::handle");
        const bool active_inspector_tab = selector == QLatin1String("QTabBar#AttributeTabBar::tab:selected") ||
            selector == QLatin1String("QTabBar#ClonerAttributeTabBar::tab:selected") ||
            selector == QLatin1String("QTabBar#ColorPanelTabBar::tab:selected");
        const bool file_browser_action = selector == QLatin1String("QPushButton#FileBrowserAccept");
        const auto pseudo = selector.indexOf(u':', selector.lastIndexOf(u' ') + 1);
        selector.insert(pseudo < 0 ? selector.size() : pseudo, filter);
        selectors.append(selector);
        if ((theme == UiTheme::LatteAmber || custom) && (accent_ink || file_browser_action)) {
          auto ink_selector = selector;
          if (custom) ink_selector.insert(ink_selector.indexOf(filter),
              QStringLiteral("[_vectoThemeBase=\"%1\"]").arg(static_cast<int>(UiTheme::LatteAmber)));
          if (file_browser_action) ink_selector += QStringLiteral(":enabled");
          ink_selectors.append(ink_selector);
        }
        if ((theme == UiTheme::LatteAmber || theme == UiTheme::NeutralDark || custom) && is_gutter) gutter_selectors.append(selector);
        if ((theme == UiTheme::LatteAmber || custom) && active_inspector_tab) {
          auto active_tab = selector;
          if (custom) active_tab.insert(active_tab.indexOf(filter),
              QStringLiteral("[_vectoThemeBase=\"%1\"]").arg(static_cast<int>(UiTheme::LatteAmber)));
          active_tab_selectors.append(active_tab);
        }
        if (custom) selector.insert(selector.indexOf(filter), QStringLiteral("[_vectoBorderless=\"true\"]"));
        if ((is_borderless_theme(theme) || custom) && is_menu_surface)
          menu_selectors.append(selector);
        if ((is_borderless_theme(theme) || custom) && match.captured(2).contains(u"border")) {
          selector.insert(pseudo < 0 ? selector.size() : pseudo,
                          QStringLiteral("[_vectoControlChrome=\"true\"]"));
          control_selectors.append(selector);
        }
      }
      auto declarations = scale_style_radii(theme_style(match.captured(2), theme),
          custom ? custom_rounding : preset_rounding_percent(theme));
      if (theme == UiTheme::LatteAmber && match.captured(1).trimmed() == QLatin1String("QWidget") &&
          match.captured(2).contains(QStringLiteral("font-family:"))) {
        // Retain the reference's dark ink while matching its firmer regular text.
        declarations += QStringLiteral("font-weight:500;");
      }
      result += selectors.join(u',') + u'{' + declarations + u'}';
      if (custom && match.captured(1).trimmed() == QLatin1String("QWidget") &&
          match.captured(2).contains(QStringLiteral("font-family:"))) {
        result += selectors.join(u',') + QStringLiteral("[_vectoThemeBase=\"%1\"]{font-weight:500;}")
            .arg(static_cast<int>(UiTheme::LatteAmber));
      }
      if (!gutter_selectors.isEmpty()) {
        result += gutter_selectors.join(u',') + QStringLiteral("{background:%1;}")
            .arg(custom ? QStringLiteral("palette(midlight)") : workspace_gutter_color(theme).name());
      }
      // Accent fills remain amber; labels on those fills need primary ink.
      if (!ink_selectors.isEmpty())
        result += ink_selectors.join(u',') + QStringLiteral("{color:%1;}")
            .arg(custom ? QStringLiteral("palette(text)") : theme_color(QColor("#CCCCCC"), theme).name());
      if (!active_tab_selectors.isEmpty())
        result += active_tab_selectors.join(u',') + QStringLiteral("{color:#FFFFFF;}");
      // Keep border widths/radii for stable geometry, including local hover,
      // checked and disabled rules. Only their decorative ink disappears.
      if (!control_selectors.isEmpty())
        result += control_selectors.join(u',') + QStringLiteral("{border-color:transparent;}");
      // Separate borderless popups from the surrounding chrome by their surface,
      // without changing item highlights, separators or embedded controls.
      if (!menu_selectors.isEmpty())
        result += menu_selectors.join(u',') + (custom ? QStringLiteral("{background:palette(base);}")
                  : QStringLiteral("{background:%1;}").arg(
                        theme_color(QColor::fromRgbF(.09f, .09f, .09f), theme).name()));
    }
  }
  if (cache.size() >= 256) cache.clear();
  cache.insert(key, result);
  return result;
}

CustomUiTheme& current_custom_theme() {
  static CustomUiTheme value = [] {
    auto settings = application_settings();
    QString error;
    const auto saved = decode_ui_theme(settings.value(QStringLiteral("interface/active-custom-theme")).toByteArray(), error);
    return saved.value_or(CustomUiTheme{{}, {}, UiTheme::NeutralDark,
                                       builtin_theme_palette(UiTheme::NeutralDark)});
  }();
  return value;
}

UiTheme& current_theme() {
  static UiTheme value = [] {
    auto settings = application_settings();
    const auto saved = settings.value(QString::fromLatin1(preference_key)).toString();
    if (saved == QLatin1String("custom") && !current_custom_theme().id.isEmpty()) return UiTheme::Custom;
    for (const auto& option : ui_themes)
      if (saved == QLatin1String(option.id)) return option.theme;
    return UiTheme::NeutralDark;
  }();
  return value;
}

// Local styles are authored in the original Dark palette. Keep their source so
// repeated switching is lossless, including dialogs and popups created later.
class ThemeAdapter final : public QObject {
 public:
  explicit ThemeAdapter(QApplication* application) : QObject(application) {
    application->setStyleSheet(compiled_style(product_theme()));
    application->installEventFilter(this);
    compiled_rounding_ = active_custom_ui_theme().palette.rounding;
  }

  void apply() {
    applying_ = true;
    ++revision_;
    QList<QPointer<QWidget>> windows;
    QList<QPointer<QWidget>> visible;
    for (auto* widget : QApplication::allWidgets()) {
      if (widget->isWindow()) windows.append(widget);
      if (widget->isVisible()) visible.append(widget);
    }
    const auto palette = product_palette();
    qApp->setPalette(palette);
    for (const auto& window : windows)
      if (window && !theme_preview_root(window) && window->testAttribute(Qt::WA_SetPalette)) window->setPalette(palette);
    // Preset radii are compiled into every sheet; only a custom theme's
    // rounding edit requires recompiling. Hidden widgets recompile when shown.
    const auto rounding = active_custom_ui_theme().palette.rounding;
    if (rounding != compiled_rounding_) {
      compiled_rounding_ = rounding;
      qApp->setStyleSheet(compiled_style(product_theme()));
      for (const auto& widget : visible)
        if (widget && !theme_preview_root(widget)) apply_style(*widget);
    }
    for (const auto& widget : visible)
      if (widget) refresh(*widget);
    applying_ = false;
  }

  void preview(QWidget& root) {
    applying_ = true;
    apply_style(root);
    refresh(root);
    for (auto* child : root.findChildren<QWidget*>()) {
      apply_style(*child);
      if (child->isVisible()) refresh(*child);
    }
    applying_ = false;
  }

  void refreshSubtree(QWidget& root) {
    QScopedValueRollback<bool> applying(applying_, true);
    apply_style(root); refresh(root);
    for (auto* child : root.findChildren<QWidget*>()) { apply_style(*child); refresh(*child); }
  }

 protected:
  bool eventFilter(QObject* object, QEvent* event) override {
    if (!applying_ && (event->type() == QEvent::Polish || event->type() == QEvent::StyleChange ||
                      event->type() == QEvent::Show)) {
      if (auto* widget = qobject_cast<QWidget*>(object)) {
        applying_ = true;
        // Qt polishes a parent before its children. Compiling the children's
        // local sheets now, while they are unpolished, only stores the sheet;
        // compiling at their own Polish repolishes and re-polishes their subtree.
        if (event->type() == QEvent::Polish)
          for (auto* child : widget->children())
            if (child->isWidgetType()) apply_style(*static_cast<QWidget*>(child));
        apply_style(*widget);
        if (widget->isVisible() || event->type() == QEvent::Show) refresh(*widget);
        applying_ = false;
      }
    }
    return false;
  }

 private:
  void refresh(QWidget& widget) {
    const auto* preview = theme_preview_root(&widget);
    const auto theme = static_cast<int>(effective_ui_theme(&widget));
    const auto revision = preview ? preview->property("_vectoPreviewRevision").toULongLong() : revision_;
    const auto previous = widget.property(theme_key).toInt();
    if (widget.property(theme_key).isValid() && previous == theme &&
        widget.property("_vectoThemeRevision").toULongLong() == revision) return;
    const auto palette = preview ? preview->property("_vectoPreviewPalette").value<UiThemePalette>() : active_custom_ui_theme().palette;
    const bool borderless = is_borderless_theme(static_cast<UiTheme>(theme)) ||
        (theme == static_cast<int>(UiTheme::Custom) && palette.borderless);
    widget.setProperty(control_key, control_chrome(widget));
    widget.setProperty(theme_key, theme);
    widget.setProperty("_vectoThemeBase", theme == static_cast<int>(UiTheme::Custom)
        ? static_cast<int>(palette.base) : theme);
    widget.setProperty("_vectoBorderless", borderless);
    widget.setProperty("_vectoThemeRevision", revision);
    auto* style = widget.style();
    style->unpolish(&widget);
    const auto previous_palette = widget.palette();
    const auto themed_palette = preview ? widget_theme_palette(palette) : product_palette();
    widget.setPalette(themed_palette);
    // Qt borrows an item view's foreground from its embedded viewport when
    // polishing. A retained popup can otherwise copy the previous theme's text.
    if (auto* area = qobject_cast<QAbstractScrollArea*>(&widget))
      area->viewport()->setPalette(themed_palette);
    if (!preview && theme == static_cast<int>(UiTheme::Custom) && widget.palette() == previous_palette) {
      // Canvas-only colors do not change QPalette, but retained chrome must still refresh.
      QEvent change(QEvent::PaletteChange);
      QApplication::sendEvent(&widget, &change);
    }
    style->polish(&widget);
    widget.update();
  }

  void apply_style(QWidget& widget) {
    const auto style = widget.styleSheet();
    if (style.isEmpty()) {
      // Most widgets never had a local sheet; skip the property lookups for them.
      if (widget.dynamicPropertyNames().contains(source_key)) {
        widget.setProperty(source_key, QVariant{});
        widget.setProperty(applied_key, QVariant{});
      }
      return;
    }
    if (!widget.property(source_key).isValid() || style != widget.property(applied_key).toString())
      widget.setProperty(source_key, style);
    const auto* preview = theme_preview_root(&widget);
    const auto preview_palette = preview
        ? preview->property("_vectoPreviewPalette").value<UiThemePalette>() : UiThemePalette{};
    auto themed = preview
        ? compiled_style(widget.property(source_key).toString(), preview_palette.rounding)
        : compiled_style(widget.property(source_key).toString());
    if (preview) themed = resolve_palette_theme_style(std::move(themed), preview_palette);
    widget.setProperty(applied_key, themed);
    if (themed != style) widget.setStyleSheet(themed);
  }

  bool applying_{};
  qulonglong revision_{};
  int compiled_rounding_{100};
};

QPointer<ThemeAdapter> adapter;

}  // namespace

UiTheme ui_theme() { return current_theme(); }

const CustomUiTheme& active_custom_ui_theme() { return current_custom_theme(); }

bool set_custom_ui_theme(const CustomUiTheme& theme) {
  QString error;
  if (!decode_ui_theme(encode_ui_theme(theme), error)) return false;
  auto settings = application_settings();
  settings.setValue(QStringLiteral("interface/active-custom-theme"), encode_ui_theme(theme));
  settings.setValue(QString::fromLatin1(preference_key), QStringLiteral("custom"));
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  current_custom_theme() = theme;
  current_theme() = UiTheme::Custom;
  initialize_ui_theme();
  return true;
}

void set_theme_preview(QWidget& root, UiTheme theme, const UiThemePalette& palette) {
  root.setProperty("_vectoPreviewTheme", static_cast<int>(theme));
  root.setProperty("_vectoPreviewPalette", QVariant::fromValue(palette));
  root.setProperty("_vectoPreviewRevision", root.property("_vectoPreviewRevision").toULongLong() + 1);
  if (!adapter) initialize_ui_theme();
  // Qt resolves palette(...) against QApplication, not a widget's palette.
  // Resolve the shared rules locally for this small preview, keeping the global
  // compiled sheet and the application's hidden inspector trees untouched.
  if (root.styleSheet().isEmpty()) set_themed_style_sheet(root, product_theme());
  if (adapter) adapter->preview(root);
}

void set_themed_style_sheet(QWidget& widget, const QString& source) {
  const auto themed = compiled_style(source);
  widget.setProperty(source_key, source);
  widget.setProperty(applied_key, themed);
  widget.setStyleSheet(themed);
}

void refresh_themed_widget(QWidget& widget) {
  if (!adapter) initialize_ui_theme();
  if (adapter) adapter->refreshSubtree(widget);
}

void initialize_ui_theme() {
  if (!qApp) return;
  if (!adapter) adapter = new ThemeAdapter(qApp);
  adapter->apply();
}

bool set_ui_theme(UiTheme theme) {
  const auto option = std::find_if(ui_themes.begin(), ui_themes.end(),
      [theme](const auto& entry) { return entry.theme == theme; });
  if (option == ui_themes.end()) return false;
  if (theme == ui_theme()) return true;
  auto settings = application_settings();
  settings.setValue(QString::fromLatin1(preference_key), QString::fromLatin1(option->id));
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  current_theme() = theme;
  initialize_ui_theme();
  return true;
}

}  // namespace vecto::ui::windows
