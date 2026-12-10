auto* fx_menu = new QMenu(creation_bar_->categories()[5]);
fx_menu->setObjectName(QStringLiteral("ToolbarFxMenu"));
creation_actions_->populate_fx_menu(*fx_menu, QStringLiteral("Toolbar"), QStringLiteral("Toolbar"));
creation_bar_->categories()[5]->setPopupMenu(fx_menu);
