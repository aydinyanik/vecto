#include "color_picker_widgets.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "ui_theme_colors.hpp"

#include <QtGui/QWindow>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QGraphicsView>
#include <tuple>

namespace vecto::ui::windows {

ColorCard::ColorCard(QString label, Callbacks callbacks, QWidget* parent)
  : QWidget(parent), label_(std::move(label)), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("activeFillColorCard"));
  setAccessibleName(label_ +
      QStringLiteral(". Click to open picker; drag to sample canvas working color or external screen (assumed sRGB)"));
  setFocusPolicy(Qt::StrongFocus);
  setCursor(system_cursor(Qt::PointingHandCursor));
  setMinimumSize(174, 46);
  setDefaultValue(color_);
}

void ColorCard::setDefaultValue(core::Color value) {
  bind_property_default(this, value, [self = QPointer<ColorCard>(this)](core::Color next) {
    if (self) self->editValue(next);
  });
}

void ColorCard::editValue(core::Color value) {
  if (!eyedropper_.pressed()) edit_color_value(*this, callbacks_, value);
}

void ColorCard::setColor(core::Color color) {
  color_ = color;
  refresh_swatch_link();
  update();
}

void ColorCard::configureSwatchLink(core::EditorServices& editor, SwatchLinkBadge::AddressProvider addresses,
                                    std::function<void()> changed, std::function<void(QString)> failed) {
  if (!link_) link_ = new SwatchLinkBadge(this);
  link_->setObjectName(objectName() + QStringLiteral("SwatchLinkBadge"));
  link_editor_ = &editor;
  link_->configure(editor, std::move(addresses), std::move(changed), std::move(failed));
  link_->attachFieldMenu(this);
  link_->attachFieldDrop(this);
  link_->move(width() - 46, (height() - link_->height()) / 2);
  refresh_swatch_link();
}

void ColorCard::refresh_swatch_link() {
  if (!link_ || !link_editor_) return;
  const auto& link = link_->refresh();
  link_mixed_ = link.state == SwatchLinkSummary::State::mixed;
  if (link.state == SwatchLinkSummary::State::linked)
    if (const auto value = core::sampled_swatch_color(link_editor_->session.document(), link.swatch, link_editor_->timeline.current_frame()))
      color_ = *value;
  const auto tip = link_mixed_ ? link.breakdown : link.state == SwatchLinkSummary::State::linked
      ? QStringLiteral("Linked to '%1' · edits affect %2 uses").arg(link.name).arg(link.uses) : QString{};
  if (toolTip() != tip) setToolTip(tip);
}

void ColorCard::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  if (link_) link_->move(width() - 46, (height() - link_->height()) / 2);
}

core::Color ColorCard::color() const noexcept { return color_; }

void ColorCard::setMixedColor(bool mixed) {
  mixed_color_ = mixed;
  setAccessibleDescription(mixed ? QStringLiteral("Multiple color values") : QString{});
  update();
}

void ColorCard::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#3A3A3A"))), 1.0));
  painter.setBrush(theme_color(hasFocus() ? QColor(QStringLiteral("#343631"))
      : isEnabled() ? QColor(QStringLiteral("#191A18")) : QColor(QStringLiteral("#20211F"))));
  const qreal radius = ui_corner_radius(7, this);
  painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), radius, radius);

  const bool mixed = mixed_color_ || link_mixed_;
  const QRect swatch = mixed ? QRect(10, (height() - 18) / 2, 36, 18)
                             : QRect(10, (height() - 28) / 2, 28, 28);
  QPainterPath swatch_shape;
  swatch_shape.addRoundedRect(QRectF(swatch), radius, radius);
  if (mixed) {
    paint_mixed_color_swatch(painter, swatch, qRound(radius));
  } else {
    if (color_.alpha < 1.0) paint_checkerboard(painter, swatch_shape, swatch, 6);
    painter.save();
    painter.setClipPath(swatch_shape);
    painter.fillRect(swatch, qt_color(color_));
    painter.restore();
  }

  const int text_x = mixed ? 54 : 48;
  QFont label_font = font(); label_font.setPointSizeF(8.0); label_font.setBold(true);
  painter.setFont(label_font);
  painter.setPen(theme_color(isEnabled() ? QColor(QStringLiteral("#858882"))
                             : QColor(QStringLiteral("#5F625D"))));
  painter.drawText(QRect(text_x, 6, width() - text_x - 27, 15),
                   Qt::AlignLeft | Qt::AlignVCenter, label_);
  QFont value_font = font(); value_font.setPointSizeF(10.0); value_font.setBold(true);
  painter.setFont(value_font);
  painter.setPen(theme_color(isEnabled() ? QColor(QStringLiteral("#D8D9D4"))
                             : QColor(QStringLiteral("#6C6E69"))));
  painter.drawText(QRect(text_x, 20, width() - text_x - 27, 20),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   mixed ? QStringLiteral("Multiple colors")
                         : link_ && link_->summary().state == SwatchLinkSummary::State::linked
                             ? link_->summary().name
                             : QString::fromStdString(core::color_hex(color_)));
  const auto chevron = ui_icon(
      u"chevron-down", {16, 16},
      isEnabled() ? QByteArrayLiteral("#747872") : QByteArrayLiteral("#555853"),
      devicePixelRatioF());
  chevron.paint(&painter, QRect(width() - 24, height() / 2 - 8, 16, 16));
}

void ColorCard::mousePressEvent(QMouseEvent* event) {
  if (!eyedropper_.press(event)) QWidget::mousePressEvent(event);
}

void ColorCard::mouseMoveEvent(QMouseEvent* event) { eyedropper_.move(event); }

void ColorCard::mouseReleaseEvent(QMouseEvent* event) {
  if (!eyedropper_.release(event)) QWidget::mouseReleaseEvent(event);
}

void ColorCard::keyPressEvent(QKeyEvent* event) {
  if (!eyedropper_.key(event)) QWidget::keyPressEvent(event);
}

void ColorCard::apply_sample(core::Color sampled) {
  const auto next = application::with_sampled_rgb(color_, sampled);
  if (next == color_ && (!mixed_color_ || eyedropper_.previewed())) return;
  eyedropper_.mark_previewed();
  color_ = next; update();
  if (callbacks_.preview) callbacks_.preview(next);
}

ColorPickerPopover::~ColorPickerPopover() {
  // Callers' callbacks can own the bindings that reset these hooks on release.
  // Release them while every member is alive, not in reverse member order.
  [[maybe_unused]] const auto released = std::tuple{std::move(callbacks_), std::move(swatch_hooks_),
      std::move(preview_component_), std::move(component_state_), std::move(refresh_animation_)};
}

ColorPickerPopover::ColorPickerPopover(Callbacks callbacks, QWidget* parent)
  : QFrame(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint),
      callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("colorPickerPopover"));
  setAccessibleName(QStringLiteral("Fill color picker popout"));
  setAttribute(Qt::WA_DeleteOnClose, false);
  setAttribute(Qt::WA_TranslucentBackground);
  setAutoFillBackground(false);
  setFocusPolicy(Qt::StrongFocus);
  TabletInput::enable_mouse_capture(*this);
  setMinimumSize(760, 402);
  // Native popup windows grab desktop shortcuts on X11. Dismiss this tool
  // window through ordinary application mouse events instead.
  qApp->installEventFilter(this);
  setStyleSheet(QStringLiteral(
      "#colorPickerPopover{background:transparent;border:0;}"
      "#colorPickerPopover QLabel{background:transparent;}"
      "#colorPickerPopover QToolButton[colorModelButton='true']{background:#151613;"
      "border:1px solid #353630;border-radius:15px;padding:6px 12px;color:#D1D2CC;}"
      "#colorPickerPopover QToolButton[colorModelButton='true']:checked{border-color:#E48A3A;"
      "color:#EEEEEE;background:#33291F;}"
      "#rgbaModeGroup{background:transparent;border:0;}"
      "#rgbaModeGroup QToolButton{min-height:28px;max-height:28px;background:#171815;"
      "border:1px solid #34352F;border-radius:0;color:#BFC1BB;padding:0 8px;}"
      "#rgbaModeGroup QToolButton[modeEdge='first']{border-top-left-radius:6px;"
      "border-bottom-left-radius:6px;}"
      "#rgbaModeGroup QToolButton[modeEdge='last']{border-left:0;border-top-right-radius:6px;"
      "border-bottom-right-radius:6px;}"
      "#rgbaModeGroup QToolButton:checked{border-color:#E48A3A;color:#EEEEEE;"
      "background:#33291F;}"
      "#rgbaModeGroup QToolButton[modeEdge='last']:checked{border-left:1px solid #E48A3A;}"
      "#colorPickerPopover QPushButton{background:#171815;border:1px solid #34352F;"
      "border-radius:6px;color:#D7D8D1;padding:4px;}"
      "#colorPickerPopover QPushButton:hover{background:#2B2D28;border-color:#55584F;}"
      "#colorPickerPopover QPushButton:pressed{background:#11120F;}"
      "#colorPickerPopover QLineEdit{"
      "background:#171815;border:1px solid #34352F;border-radius:6px;color:#D7D8D1;padding:4px;}"
      "#colorPickerPopover QDoubleSpinBox,#colorPickerPopover QSpinBox{"
      "background:#171815;border:1px solid #34352F;border-radius:6px;color:#D7D8D1;padding:0;}"
      "#colorPickerPopover QDoubleSpinBox QLineEdit,#colorPickerPopover QSpinBox QLineEdit{"
      "background:transparent;border:0;border-radius:0;padding:0;}"
      // QLineEdit positions its own action buttons; the toolbar minimum height
      // and padding from the application theme must not enlarge them afterward.
      "#colorPickerPopover QLineEdit QToolButton{"
      "min-height:0;padding:0;border:0;background:transparent;}"
      "#colorPickerPopover QLineEdit[invalidInput='true'],"
      "#colorPickerPopover QDoubleSpinBox[invalidInput='true']{border:1px solid #D95A55;}"));

  auto* root = new QVBoxLayout(this); root->setContentsMargins(26, 16, 26, 24); root->setSpacing(7);
  auto* modes = new QHBoxLayout; modes->setSpacing(6);
  accept_ = new QPushButton(QStringLiteral("✓"), this);
  cancel_ = new QPushButton(QStringLiteral("×"), this);
  for (auto* button : {accept_, cancel_}) button->setFixedSize(30, 28);
  accept_->setObjectName(QStringLiteral("ColorPickerAccept"));
  cancel_->setObjectName(QStringLiteral("ColorPickerCancel"));
  accept_->setAccessibleName(QStringLiteral("Accept color and return to Appearance"));
  cancel_->setAccessibleName(QStringLiteral("Cancel color and return to Appearance"));
  accept_->hide(); cancel_->hide();
  connect(accept_, &QPushButton::pressed, this, [this] {
    accept_explicit_edit();
  });
  connect(cancel_, &QPushButton::pressed, this, [this] { cancel_explicit_edit(); });
  modes->addWidget(accept_); modes->addWidget(cancel_); modes->addSpacing(64); modes->addStretch();
  constexpr auto& model_values = application::kColorModels;
  for (std::size_t index = 0; index < mode_buttons_.size(); ++index) {
    auto* button = new QToolButton(this); button->setCheckable(true); button->setAutoExclusive(true);
    button->setProperty("colorModelButton", true);
    button->setText(QString::fromLatin1(application::color_model_name(model_values[index]).data(),
                                        static_cast<int>(application::color_model_name(model_values[index]).size())));
    button->setAccessibleName(button->text() + QStringLiteral(" color model"));
    connect(button, &QToolButton::clicked, this, [this, model = model_values[index]] {
      remember_coordinates(); model_ = model; update_graphical_channels(); refresh_controls();
    });
    mode_buttons_[index] = button; modes->addWidget(button);
  }
  modes->addStretch();
  sampler_ = new ScreenSamplerButton(
      {[this] {
         if (callbacks_.sampling_started) callbacks_.sampling_started();
         sampling_suspended_ = true;
         hide();
       },
         [this](core::Color color) { apply_color(color, true); },
         [this](core::Color color) {
           if (callbacks_.sampling_cancelled) {
             refreshAnimatedColor(color);
             callbacks_.sampling_cancelled();
           } else apply_color(color, true);
         },
       [this] {
         sampling_suspended_ = false;
         show(); raise(); activateWindow(); setFocus(Qt::OtherFocusReason);
       }}, this);
  modes->addWidget(sampler_);
  auto utility_button = [this, modes](QStringView icon, QString tooltip,
                                      std::function<void(QPushButton*)> action) {
    auto* button = new QPushButton(this); button->setFixedSize(28, 28);
    set_icon_button(button, icon, tooltip, {17, 17});
    connect(button, &QPushButton::clicked, this, [button, action = std::move(action)] {
      action(button);
    });
    modes->addWidget(button);
  };
  utility_button(u"clipboard-paste", QStringLiteral("Paste and parse color text"),
                 [this](QPushButton* button) { paste_text_color(*button); });
  utility_button(u"copy", QStringLiteral("Copy color for Vecto"),
                 [this](QPushButton*) { copy_application_color(); });
  utility_button(u"clipboard-paste", QStringLiteral("Paste Vecto color"),
                 [this](QPushButton* button) { paste_application_color(*button); });
  root->addLayout(modes);

  auto* body = new QHBoxLayout; body->setSpacing(14);
  auto* preview_column = new QVBoxLayout; preview_column->setSpacing(10);
  preview_ = new ColorPreview(this);
  preview_->setFixedSize(150, 150); preview_column->addWidget(preview_);
  auto* history_row = new QHBoxLayout; history_row->setSpacing(4); history_row->addStretch();
  for (std::size_t index = 0; index < history_buttons_.size(); ++index) {
    auto* history = new HistoryColorButton(this); history->hide();
    connect(history, &QPushButton::clicked, this, [this, history] {
      apply_color(history->color());
    });
    history_buttons_[index] = history; history_row->addWidget(history);
  }
  history_row->addStretch(); preview_column->addLayout(history_row);
  gamut_ = new QLabel(this); gamut_->setObjectName(QStringLiteral("ColorPickerGamut"));
  gamut_->setWordWrap(true); gamut_->setFixedWidth(150); gamut_->hide();
  gamut_->setStyleSheet(QStringLiteral("color:#FFB34D;"));
  preview_column->addWidget(gamut_);
  body->addLayout(preview_column);
  auto* components = new QGridLayout; components->setHorizontalSpacing(8); components->setVerticalSpacing(8);
  for (int row = 0; row < 4; ++row) {
    labels_[static_cast<std::size_t>(row)] = new QLabel(this);
    labels_[static_cast<std::size_t>(row)]->setFixedWidth(26);
    sliders_[static_cast<std::size_t>(row)] = new ColorComponentSlider(this);
    values_[static_cast<std::size_t>(row)] = new CompactScrubbableSpinBox(this);
    values_[static_cast<std::size_t>(row)]->setButtonSymbols(QAbstractSpinBox::NoButtons);
    values_[static_cast<std::size_t>(row)]->setFixedWidth(110);
    values_[static_cast<std::size_t>(row)]->setObjectName(QStringLiteral("ColorPickerModel%1").arg(row));
    values_[static_cast<std::size_t>(row)]->setEditingCanceledCallback([this] { cancel_explicit_edit(); });
    const int grid_row = row == 3 ? 4 : row;  // Alpha stays last, below the CMYK K row.
    components->addWidget(labels_[static_cast<std::size_t>(row)], grid_row, 0);
    components->addWidget(sliders_[static_cast<std::size_t>(row)], grid_row, 1);
    components->addWidget(values_[static_cast<std::size_t>(row)], grid_row, 2);
    connect(sliders_[static_cast<std::size_t>(row)], &QSlider::valueChanged, this,
            [this, row](int value) {
      if (refreshing_) return;
      if (row == 3) { apply_alpha(value / 1000.0); return; }
      channels_.values[static_cast<std::size_t>(row)] =
          minima_[static_cast<std::size_t>(row)] + value / 1000.0 *
          (maxima_[static_cast<std::size_t>(row)] - minima_[static_cast<std::size_t>(row)]);
      if (model_ == application::ColorModel::oklch && preview_component_) {
        apply_component(core::kColorAnimationComponents[row], channels_.values[row] / (row == 0 ? 100.0 : 1.0));
        return;
      }
      apply_channels();
    });
    connect(sliders_[static_cast<std::size_t>(row)], &QSlider::sliderReleased, this, [this, row] {
      if (row < 3 && reset_slider_ranges_[static_cast<std::size_t>(row)]) refresh_controls();
    });
    connect(values_[static_cast<std::size_t>(row)], &QDoubleSpinBox::valueChanged, this,
            [this, row](double value) {
      if (refreshing_) return;
      if (row == 3) { apply_alpha(value); return; }
      if (model_ == application::ColorModel::oklch && preview_component_) {
        apply_component(core::kColorAnimationComponents[row], value / (row == 0 ? 100.0 : 1.0)); return;
      }
      if (model_ == application::ColorModel::rgb) { apply_rgb_component(row, value); return; }
      channels_.values[static_cast<std::size_t>(row)] = value;
      apply_channels();
    });
  }
  black_label_ = new QLabel(QStringLiteral("K"), this); black_label_->setFixedWidth(26);
  black_slider_ = new ColorComponentSlider(this);
  black_value_ = new CompactScrubbableSpinBox(this);
  black_value_->setButtonSymbols(QAbstractSpinBox::NoButtons); black_value_->setFixedWidth(110);
  black_value_->setObjectName(QStringLiteral("ColorPickerModelK"));
  black_value_->setEditingCanceledCallback([this] { cancel_explicit_edit(); });
  components->addWidget(black_label_, 3, 0); components->addWidget(black_slider_, 3, 1);
  components->addWidget(black_value_, 3, 2);
  connect(black_slider_, &QSlider::valueChanged, this, [this](int value) {
    if (refreshing_) return;
    channels_.black = value / 10.0; apply_channels();
  });
  connect(black_value_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_) return;
    channels_.black = value; apply_channels();
  });
  components->setColumnStretch(1, 1); setup_swatch_ui(*root, *modes, *body, components); root->addLayout(body);
  setup_ink_row(*root);

  auto* text_footer = new QHBoxLayout; text_footer->setSpacing(7);
  text_footer->addWidget(new QLabel(QStringLiteral("HEX · SDR"), this));
  hex_ = new QLineEdit(this); hex_->setFixedWidth(150); hex_->setMinimumHeight(30);
  hex_->setAccessibleName(QStringLiteral("Hex color value"));
  hex_->setToolTip(QStringLiteral("Bounded sRGB hex preview. Editing replaces the color; use Copy color for Vecto for lossless HDR transfer."));
  text_footer->addWidget(hex_);
  text_footer->addWidget(new QLabel(QStringLiteral("CSS"), this));
  css_ = new QLineEdit(this); css_->setReadOnly(true); css_->setMinimumHeight(30);
  css_->setAccessibleName(QStringLiteral("CSS color value"));
  css_->setToolTip(QStringLiteral("SDR CSS representation; use Copy color for Vecto to retain floating RGB, alpha and encoding."));
  text_footer->addWidget(css_, 1); root->addLayout(text_footer);
#include "color_picker_hdr_setup.inc"
#include "color_picker_rgba_setup.inc"
  const auto add_copy_action = [this](QLineEdit& field, QString tooltip) {
    auto* action = field.addAction(ui_icon(u"copy", {16, 16}, "#AEB0AA"),
                                   QLineEdit::TrailingPosition);
    action->setToolTip(tooltip);
    connect(action, &QAction::triggered, this,
            [field_ptr = &field] { QApplication::clipboard()->setText(field_ptr->text()); });
  };
  add_copy_action(*hex_, QStringLiteral("Copy Hex color"));
  add_copy_action(*css_, QStringLiteral("Copy CSS color"));
  connect(hex_, &QLineEdit::textChanged, this, [this](const QString& text) {
    if (refreshing_) return;
    const auto parsed = application::parse_color_string(text.trimmed().toStdString());
    hex_->setProperty("invalidInput", !parsed.has_value());
    hex_->style()->unpolish(hex_); hex_->style()->polish(hex_); hex_->update();
    if (parsed && *parsed != color_) {
      // A valid short Hex prefix must not rewrite the active typing buffer
      // before the user finishes a six/eight-digit value (including alpha).
      const auto typed = text;
      const auto cursor = hex_->cursorPosition();
      apply_color(*parsed);
      const QSignalBlocker blocked(hex_);
      hex_->setText(typed); hex_->setCursorPosition(cursor);
    }
  });
  connect(hex_, &QLineEdit::editingFinished, this, [this] {
    if (refreshing_) return;
    // Only actual text changes author color. The formatted SDR preview must
    // never become input on focus loss or acceptance of an untouched HDR color.
    refresh_controls();
  });
  for (auto* field : colorEditors())
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] {
      if (!refreshing_) refresh_controls();
    });
}

void ColorPickerPopover::setDefaultValue(core::Color color) { default_color_ = color; }

void ColorPickerPopover::setStableSamplingSource(bool enabled) {
  sampler_->setStableSamplingSource(enabled);
}
void ColorPickerPopover::setEffectInputSampling(EffectInputProvider effects) {
  sampler_->setEffectInputSampling(std::move(effects));
}

void ColorPickerPopover::setMixedColor(bool mixed) {
  mixed_color_ = mixed;
  if (active_ && !refreshing_) refresh_controls();
}

CompactScrubbableSpinBox* ColorPickerPopover::exposureEditor() const { return exposure_; }

std::array<CompactScrubbableSpinBox*, 9> ColorPickerPopover::colorEditors() const {
return {values_[0], values_[1], values_[2], values_[3], rgba_[0], rgba_[1], rgba_[2], rgba_[3], black_value_};
}

void ColorPickerPopover::setComponentEditing(
    std::function<std::optional<core::Color>(core::ColorAnimationComponent, double)> preview,
    std::function<std::optional<ComponentState>()> state, std::function<void()> refresh) {
  preview_component_ = std::move(preview); component_state_ = std::move(state);
  refresh_animation_ = std::move(refresh);
}

std::optional<core::ColorAnimationComponent> ColorPickerPopover::animationComponent(QWidget* field) const {
if (field == values_[3] || field == rgba_[3]) return core::ColorAnimationComponent::alpha;
if (model_ == application::ColorModel::oklch)
for (std::size_t i = 0; i < 3; ++i) if (field == values_[i]) return core::kColorAnimationComponents[i];
return {};
}

void ColorPickerPopover::cancelEditing() {
  sampler_->cancelSampling(false);
  sampling_suspended_ = false;
  cancel_explicit_edit();
}

void ColorPickerPopover::rememberColor(core::Color color) {
  std::erase(history_, color);
  history_.insert(history_.begin(), color);
  if (history_.size() > history_buttons_.size()) history_.resize(history_buttons_.size());
  refresh_history();
}

void ColorPickerPopover::showBelow(QWidget& anchor, core::Color color, Callbacks callbacks,
               QString accessible_role, bool explicit_actions) {
  if (isVisible()) { hide(); return; }
  callbacks_ = std::move(callbacks);
  setAccessibleName(std::move(accessible_role) + QStringLiteral(" color picker popout"));
  explicit_actions_ = explicit_actions;
  accept_->setVisible(explicit_actions_);
  cancel_->setVisible(explicit_actions_);
  showBelow(anchor, color);
}

namespace {
// `point` of `anchor` on screen. A widget in a graphics proxy (a node card's editor) maps
// through its scene and view; its own window is never shown.
QPoint anchor_global(const QWidget& anchor, QPoint point) {
  const auto* window = anchor.window();
  auto* proxy = window->graphicsProxyWidget();
  if (!proxy || !proxy->scene() || proxy->scene()->views().empty()) return anchor.mapToGlobal(point);
  const auto* view = proxy->scene()->views().front();
  const auto scene = proxy->mapToScene(QPointF(anchor.mapTo(window, point)));
  return view->viewport()->mapToGlobal(view->mapFromScene(scene));
}
}  // namespace

void ColorPickerPopover::showBelow(QWidget& anchor, core::Color color) {
  if (isVisible()) { hide(); return; }
  if (!callbacks_.begin || !callbacks_.begin()) return;
  if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
    // Wayland ignores requested positions for top-level tool windows. Use a
    // native child so the picker can be anchored and raised above the canvas.
    // Leave popups and graphics proxies (a node card's editor): a child of either is clipped
    // to it, so the picker joins the window that shows them.
    auto* host = anchor.window();
    while (true) {
      if (host->windowType() == Qt::Popup && host->parentWidget()) {
        host = host->parentWidget()->window();
        continue;
      }
      auto* proxy = host->graphicsProxyWidget();
      if (!proxy || !proxy->scene() || proxy->scene()->views().empty()) break;
      host = proxy->scene()->views().front()->window();
    }
    if (isWindow() || parentWidget() != host) setParent(host, Qt::Widget);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
  }
  anchor_ = &anchor;
  if (const auto profile = document_color_profile(anchor); profile != profile_) {
    profile_ = profile;
    apply_profile_encodings();
  }
  output_profile_ = output_color_profile(anchor);
  cmyk_profile_ = document_cmyk_profile_label(anchor);
  model_coordinates_ = {}; rgb_hue_ = oklch_hue_ = 0.0;
  active_ = true; color_ = color; finish_exposure(); rebase_graphical_color();
  rememberColor(color); refresh_controls();
  show_swatch_page(false); refreshSwatches();
  fitToContent();
  QPoint desired = anchor_global(anchor, QPoint(0, anchor.height() + 6));
  // A node card's swatch keeps the picker beside the card, not at the canvas corner.
  const bool card = anchor.window()->graphicsProxyWidget() != nullptr;
  if (explicit_actions_ && !card) {
    for (auto* widget : QApplication::allWidgets()) {
      if (widget->objectName() == QStringLiteral("skiaCanvas") && widget->isVisible()) {
        desired = widget->mapToGlobal(QPoint(12, 12));
        break;
      }
    }
  }
  const QRect available = !isWindow()
      ? QRect(parentWidget()->mapToGlobal(QPoint{}), parentWidget()->size())
      : (anchor.screen() ? anchor.screen()->availableGeometry() : QRect(desired, size()));
  // Without room below the card's swatch, open above it rather than over it.
  if (card && desired.y() + height() > available.bottom() - 8)
    desired.setY(anchor_global(anchor, QPoint(0, -6)).y() - height());
  const int x = std::clamp(desired.x(), available.left() + 8,
                           std::max(available.left() + 8, available.right() - width() - 8));
  const int y = std::clamp(desired.y(), available.top() + 8,
                           std::max(available.top() + 8, available.bottom() - height() - 8));
  const QPoint global(x, y);
  move(isWindow() ? global : parentWidget()->mapFromGlobal(global));
  show(); raise(); activateWindow(); setFocus(Qt::OtherFocusReason);
}

bool ColorPickerPopover::eventFilter(QObject* watched, QEvent* event) {
  if (watched == this && (event->type() == QEvent::UngrabMouse ||
                         event->type() == QEvent::WindowDeactivate)) end_window_drag();
  if (isVisible() && event->type() == QEvent::MouseButtonPress) {
    if (auto* target = qobject_cast<QWidget*>(watched)) {
      bool owned = false;
      for (QObject* parent = target; !owned && parent; parent = parent->parent())
        owned = parent == this || parent == anchor_.data();
      const bool dropdown_popup = target->window()->windowType() == Qt::Popup;
      if (!owned && !dropdown_popup) hide();
    }
  }
  return QFrame::eventFilter(watched, event);
}

void ColorPickerPopover::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) {
    QFrame::mousePressEvent(event);
    return;
  }
  // Empty layout containers propagate their presses here. Controls and previews
  // keep their own gestures, even if they ignore a particular mouse press.
  for (auto* surface = childAt(event->position().toPoint()); surface && surface != this;
       surface = surface->parentWidget()) {
    if (!surface->layout() || surface->focusPolicy() != Qt::NoFocus) {
      QFrame::mousePressEvent(event);
      return;
    }
  }
  drag_start_ = event->globalPosition().toPoint();
  drag_offset_ = drag_start_ - mapToGlobal(QPoint{});
  dragging_ = false;
  if (!isWindow() || !QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) grabMouse();
  event->accept();
}

void ColorPickerPopover::mouseMoveEvent(QMouseEvent* event) {
  if (!drag_offset_) {
    QFrame::mouseMoveEvent(event);
    return;
  }
  if (!event->buttons().testFlag(Qt::LeftButton)) {
    end_window_drag();
    return;
  }
  event->accept();
  const QPoint global = event->globalPosition().toPoint();
  if (!dragging_ && (global - drag_start_).manhattanLength() < QApplication::startDragDistance()) return;
  dragging_ = true;
  // Only top-level Wayland windows need a compositor-owned move. Native child
  // popovers use parent-local coordinates while preserving the grab point.
  if (isWindow() && QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) {
    end_window_drag();
    if (windowHandle()) windowHandle()->startSystemMove();
  } else {
    const QPoint desired = global - *drag_offset_;
    move(isWindow() ? desired : parentWidget()->mapFromGlobal(desired));
  }
}

void ColorPickerPopover::mouseReleaseEvent(QMouseEvent* event) {
  if (drag_offset_ && event->button() == Qt::LeftButton) {
    end_window_drag();
    event->accept();
    return;
  }
  QFrame::mouseReleaseEvent(event);
}

void ColorPickerPopover::end_window_drag() {
  drag_offset_.reset();
  dragging_ = false;
  if (mouseGrabber() == this) releaseMouse();
}

void ColorPickerPopover::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF panel = QRectF(rect()).adjusted(10, 6, -10, -12);
  const qreal radius = ui_corner_radius(12, this);
  painter.setPen(Qt::NoPen);
  for (int spread = 8; spread >= 1; --spread) {
    const qreal extent = spread * 0.55;
    const QRectF shadow = panel.adjusted(-extent, -extent, extent, extent).translated(0, 3);
    painter.setBrush(QColor(0, 0, 0, 3 + (8 - spread) * 2));
    painter.drawRoundedRect(shadow, radius + extent, radius + extent);
  }
  painter.setPen(QPen(theme_color(QColor(QStringLiteral("#41423D"))), 1));
  painter.setBrush(theme_color(QColor(QStringLiteral("#22231F"))));
  painter.drawRoundedRect(panel, radius, radius);
}

void ColorPickerPopover::hideEvent(QHideEvent* event) {
  end_window_drag();
  QFrame::hideEvent(event);
  if (sampling_suspended_) return;
  sampler_->cancelSampling(false);
  if (!active_) return;
  active_ = false;
  rememberColor(color_);
  if (callbacks_.commit) callbacks_.commit();
}

void ColorPickerPopover::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && drag_offset_) {
    end_window_drag();
    event->accept(); return;
  }
  if (event->key() == Qt::Key_Escape && active_) {
    cancel_explicit_edit();
    event->accept(); return;
  }
  QFrame::keyPressEvent(event);
}

void ColorPickerPopover::fitToContent() {
  ensurePolished();
  const auto size_editor = [](CompactScrubbableSpinBox* editor) {
    editor->ensurePolished();
    auto* line = editor->findChild<QLineEdit*>();
    line->ensurePolished();
    // Include the shared scrub editor's label/track text margins and the
    // enclosing one-pixel border, using the actual platform font metrics.
    editor->setMinimumHeight(std::max(editor->minimumSizeHint().height(),
                                      line->minimumSizeHint().height() + 2));
  };
  for (auto* editor : colorEditors()) size_editor(editor);
  size_editor(exposure_);
  layout()->activate();
  adjustSize();
}

void ColorPickerPopover::accept_explicit_edit() {
  if (!active_) return;
  active_ = false;
  rememberColor(color_);
  if (callbacks_.commit) callbacks_.commit();
  hide();
}

void ColorPickerPopover::cancel_explicit_edit() {
  if (!active_) return;
  active_ = false;
  if (callbacks_.cancel) callbacks_.cancel();
  hide();
}

void ColorPickerPopover::show_clipboard_error(QWidget& anchor, QString message) {
  QToolTip::showText(anchor.mapToGlobal(QPoint(anchor.width(), anchor.height())),
                     std::move(message), &anchor);
}

void ColorPickerPopover::apply_profile_encodings() {
  const bool srgb = profile_ == core::ColorProfile::srgb;
  const auto name = srgb ? QStringLiteral("sRGB") : QString::fromLatin1(
      core::color_profile_label(profile_).data(), static_cast<qsizetype>(core::color_profile_label(profile_).size()));
  const QSignalBlocker blocked(encoding_);
  encoding_->setItemText(0, name);
  encoding_->setItemText(1, srgb ? QStringLiteral("Scene-linear RGB") : QStringLiteral("Linear ") + name);
  encoding_->setToolTip(QStringLiteral("Interpret numeric RGB as encoded or linear %1, the document color profile. "
      "Switching encoding only changes presentation, not the authored color or its keys.").arg(name));
  rgb_encoding_ = core::profile_color_space(profile_, encoding_->currentIndex() == 1);
}

void ColorPickerPopover::apply_color(core::Color color, bool sampled) {
  finish_exposure();
  color_ = color;
  mixed_color_ = false;
  rebase_graphical_color();
  refresh_controls();
  publish_color(sampled);
}

void ColorPickerPopover::refresh_history() {
  for (std::size_t index = 0; index < history_buttons_.size(); ++index) {
    const bool available = index < history_.size();
    history_buttons_[index]->setVisible(available);
    if (available) history_buttons_[index]->setColor(history_[index]);
  }
}

void ColorPickerPopover::paste_text_color(QWidget& anchor) {
  const auto parsed = application::parse_color_string(
      QApplication::clipboard()->text().toStdString());
  if (!parsed) {
    show_clipboard_error(anchor, QStringLiteral("Clipboard text does not contain a supported color"));
    return;
  }
  apply_color(*parsed);
}

void ColorPickerPopover::copy_application_color() {
  auto* mime = new QMimeData;
  QJsonObject payload{{QStringLiteral("color"), QString::fromStdString(core::color_serialized(color_))}};
  if (core::color_space_cmyk(color_.space)) {
    payload.insert(QStringLiteral("cmykProfile"), document_cmyk_profile_digest(*this));
    payload.insert(QStringLiteral("linearRgb"), QString::fromStdString(core::color_serialized(
        core::color_in_space(color_, core::ColorSpace::linear_srgb))));
  }
  const auto encoded = QJsonDocument(payload).toJson(QJsonDocument::Compact);
  mime->setData(kVectoColorMime, encoded);
  mime->setText(QString::fromStdString(application::color_rgba_string(sdr_color())));
  QApplication::clipboard()->setMimeData(mime);
}

void ColorPickerPopover::paste_application_color(QWidget& anchor) {
  const auto* mime = QApplication::clipboard()->mimeData();
  if (!mime || !mime->hasFormat(kVectoColorMime)) {
    show_clipboard_error(anchor, QStringLiteral("Clipboard does not contain a Vecto color"));
    return;
  }
  const auto payload = QJsonDocument::fromJson(mime->data(kVectoColorMime)).object();
  auto parsed = core::parse_color_serialized(payload.value(QStringLiteral("color")).toString().toStdString());
  if (parsed && core::color_space_cmyk(parsed->space)) {
    const auto source = payload.value(QStringLiteral("cmykProfile"));
    const auto linear = core::parse_color_serialized(payload.value(QStringLiteral("linearRgb")).toString().toStdString());
    if (!source.isString() || !linear || linear->space != core::ColorSpace::linear_srgb ||
        linear->alpha != parsed->alpha) parsed.reset();
    else if (source.toString() != document_cmyk_profile_digest(*this))
      parsed = core::color_in_space(*linear, core::ColorSpace::cmyk);
  }
  if (!parsed) {
    show_clipboard_error(anchor, QStringLiteral("The copied Vecto color is invalid"));
    return;
  }
  apply_color(*parsed);
}

void ColorPickerPopover::refresh_component_fields() {
  const auto state = component_state_ ? component_state_() : std::nullopt;
  if (!state) return;
  if (model_ == application::ColorModel::oklch) {
    for (std::size_t i = 0; i < 3; ++i) {
      auto& field = *values_[i];
      if (field.typingActive()) continue;
      const auto channel = core::kColorAnimationComponents[i];
      const double scale = i == 0 ? 100.0 : 1.0;
      const double value = i == 2 && state->values[1] < 1e-6 &&
          !state->explicit_values[i] && !state->transient_values[i]
          ? channels_.values[i] : state->values[i] * scale;
      const double low = i == 1 ? 0.0 : i == 0 ? -100000.0 : -1e9;
      const double high = i == 2 ? 1e9 : 100000.0;
      field.setEnabled(true);
      field.setRange(std::min(low, value), std::max(high, value));
      field.setDecimals(i == 1 ? 6 : 3);
      field.setDefaultValue(core::color_component_value(default_color_, channel) * scale);
      const auto help = QStringLiteral(
          "Independent OKLCH %1 channel; Alt-click or use the context menu to key its scalar F-curve. "
          "Component tracks override whole-color keys. Values use the actual scene-linear color, "
          "without gamut clipping. Hue uses unwrapped degrees, including multiple turns.")
          .arg(QString::fromLatin1(core::color_component_name(channel).data()));
      field.setToolTip(help);
      set_numeric_mixed(field, state->mixed[i], state->mixed[i] ? std::nullopt : std::optional{value});
      field.setAccessibleDescription((state->mixed[i] ? QStringLiteral("Multiple values. ") : QString{}) + help);
      sliders_[i]->setEnabled(true);
      sliders_[i]->setToolTip(help);
    }
  }
  for (auto* field : {values_[3], rgba_[3]}) {
    if (field->typingActive()) continue;
    const double scale = field == rgba_[3] && !rgba_normalized_ ? 255.0 : 1.0;
    set_numeric_mixed(*field, state->mixed[3], state->mixed[3] ? std::nullopt
        : std::optional{state->values[3] * scale});
    field->setAccessibleDescription(QStringLiteral("Independent coverage alpha channel. ") +
        (state->mixed[3] ? QStringLiteral("Multiple values. ") : QString{}) + field->toolTip());
  }
}

}  // namespace vecto::ui::windows
