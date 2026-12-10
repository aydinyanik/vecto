    stack_controls_ = new QWidget(content);
    stack_controls_->setObjectName(QStringLiteral("AppearanceStackControls"));
    auto* stack = new QVBoxLayout(stack_controls_);
    stack->setContentsMargins(0, 0, 0, 0);
    stack->setSpacing(5);
    root->addWidget(stack_controls_);
    auto* add = new QHBoxLayout;
    stack_heading_ = new QLabel(QStringLiteral("Appearance"), this);
    stack_heading_->setObjectName(QStringLiteral("AppearanceStackHeading"));
    auto heading_font = stack_heading_->font(); heading_font.setWeight(QFont::DemiBold);
    stack_heading_->setFont(heading_font); add->addWidget(stack_heading_, 1);
    add_fill_ = new QPushButton(QStringLiteral("Add Fill"), this);
    add_fill_->setObjectName(QStringLiteral("AppearanceAddFill"));
    add_stroke_ = new QPushButton(QStringLiteral("Add Stroke"), this);
    add_stroke_->setObjectName(QStringLiteral("AppearanceAddStroke"));
    add->addWidget(add_fill_);
    add->addWidget(add_stroke_);
    add_fx_ = new MenuButton(this);
    add_fx_->setText(QStringLiteral("Add FX"));
    add_fx_->setObjectName(QStringLiteral("AppearanceAddFx"));
    add_fx_->setPopupMode(QToolButton::InstantPopup);
#include "slice005_effect_menu_setup.inc"
    add->addWidget(add_fx_);
    add_style_ = new QPushButton(QStringLiteral("Add Style"), this);
    add_style_->setObjectName(QStringLiteral("AppearanceAddStyle"));
    unique_ = new QPushButton(QStringLiteral("Make Unique"), this);
    unique_->setObjectName(QStringLiteral("AppearanceMakeUnique"));
    add->addWidget(add_style_);
    add->addWidget(unique_);
    stack->addLayout(add);

    rows_ = new AppearanceRowsList(this);
    rows_->setObjectName(QStringLiteral("AppearanceUnifiedRows"));
    rows_->setAccessibleName(QStringLiteral("Ordered appearance stack"));
    rows_->setProperty("attributeHelpExcluded", true);
    // A Mask dropped from the Object Manager masks that Fill or Stroke; chips show its source.
    new MaskDropTarget(editor_, rows_->viewport(), [this](QPoint point) -> std::optional<MaskDropEntry> {
      const auto* row = rows_->itemAt(point);
      const auto owner = primary_owner();
      if (!row || !owner || row->data(Qt::UserRole).toString() != QStringLiteral("entry")) return std::nullopt;
      return MaskDropEntry{*owner, core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}};
    }, [this] { changed_(); }, [this](QString message) { failed_(std::move(message)); });
    if (auto* rows_delegate = dynamic_cast<HierarchyItemDelegate*>(rows_->itemDelegate())) {
      auto* thumbnails = new DrawingThumbnails(editor_, rows_);
      thumbnails->updated = [this] { rows_->viewport()->update(); };
      rows_delegate->source_thumbnail = [thumbnails](const QString& source, int device_height) {
        return thumbnails->thumbnail(core::Uuid{source.toStdString()}, DrawingThumbnails::bucket(device_height));
      };
    }
    rows_->setSelectionMode(QAbstractItemView::ExtendedSelection);
#include "slice005_effect_drop_setup.inc"
    rows_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    rows_->setContextMenuPolicy(Qt::CustomContextMenu);
    rows_->setDropRequested([this](QListWidgetItem* source, std::size_t destination) {
      return queue_drop_reorder(source, destination);
    });
    stack->addWidget(rows_);
    connect(rows_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* row) {
      // An FX Graph row also opens its graph, like the card's Edit Graph. Inspecting
      // rebuilds the rows, so the graph is read from the row first.
      std::optional<core::NodeGraphRef> graph;
      if (row && row->data(Qt::UserRole).toString() == QStringLiteral("effect") &&
          static_cast<core::EffectType>(row->data(Qt::UserRole + 6).toInt()) == core::EffectType::fx_graph)
        graph = core::NodeGraphRef{core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
                                   core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}};
      inspect_row(row);
      if (graph && node_graph_navigation()) node_graph_navigation()(*graph, std::nullopt);
    });
    auto* inspect = new QShortcut(QKeySequence(Qt::Key_Return), rows_);
    inspect->setContext(Qt::WidgetShortcut);
    connect(inspect, &QShortcut::activated, this, [this] { inspect_row(rows_->currentItem()); });
