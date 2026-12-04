#include "MapsPane.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {

MapsPane::MapsPane(QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 8);
    column->setSpacing(0);
    tabs_ = new QTabBar;
    tabs_->setObjectName(QStringLiteral("PaneTabs"));
    tabs_->setExpanding(true);
    tabs_->setDrawBase(false);
    tabs_->setFont(theme::ui(14));
    tabs_->setFocusPolicy(Qt::TabFocus);
    pages_ = new QStackedWidget;
    connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
        pages_->setCurrentIndex(index);
        if (index >= 0 && index < static_cast<int>(list_.size())) {
            fill(list_[static_cast<std::size_t>(index)]);
        }
    });
    column->addWidget(tabs_);
    column->addWidget(pages_);
    column->addStretch(1);
}

void MapsPane::addTab(const QString& title, QMenu* source, const QList<QAction*>& tools) {
    auto* page = new QWidget;
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 6, 0, 0);
    column->setSpacing(0);
    if (!tools.isEmpty()) {
        auto* bar = new QHBoxLayout;
        bar->setContentsMargins(6, 0, 6, 6);
        bar->setSpacing(4);
        for (QAction* a : tools) {
            auto* b = new QToolButton;
            b->setProperty("role", "paneTool");
            b->setDefaultAction(a);
            b->setToolButtonStyle(Qt::ToolButtonIconOnly);
            b->setIconSize(QSize(24, 24));
            b->setFixedSize(34, 34);
            b->setFocusPolicy(Qt::TabFocus);
            bar->addWidget(b);
        }
        bar->addStretch(1);
        column->addLayout(bar);
    }
    auto* rows = new QVBoxLayout;
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    column->addLayout(rows);
    column->addStretch(1);
    list_.push_back(Tab{source, rows});
    pages_->addWidget(page);
    tabs_->addTab(title.toUpper());
}

void MapsPane::refresh() {
    const int index = tabs_->currentIndex();
    if (isVisible() && index >= 0 && index < static_cast<int>(list_.size())) {
        fill(list_[static_cast<std::size_t>(index)]);
    }
}

void MapsPane::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    refresh();
}

void MapsPane::fill(const Tab& tab) {
    while (QLayoutItem* item = tab.rows->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    if (tab.source == nullptr) {
        return;
    }
    for (QAction* a : tab.source->actions()) {
        if (a->isSeparator()) {
            continue;
        }
        if (auto* heading = qobject_cast<QWidgetAction*>(a)) {
            if (auto* label = qobject_cast<QLabel*>(heading->defaultWidget())) {
                auto* title = new QLabel(label->text());
                title->setProperty("role", "mapHeading");
                title->setFont(theme::ui(12, QFont::DemiBold));
                tab.rows->addWidget(title);
            }
            continue;
        }
        if (!a->isVisible()) {
            continue;
        }
        auto* row = new QPushButton(QString(a->text()).remove(QLatin1Char('&')).remove(QChar(0x2026)));
        row->setProperty("role", "mapRow");
        row->setFont(theme::ui(15));
        row->setCursor(Qt::PointingHandCursor);
        row->setFocusPolicy(Qt::TabFocus);
        row->setEnabled(a->isEnabled());
        row->setToolTip(a->toolTip());
        if (QMenu* sub = a->menu()) {
            row->setText(row->text() + QStringLiteral("  ▸"));
            connect(row, &QPushButton::clicked, sub, [row, sub] { sub->popup(row->mapToGlobal(QPoint(0, row->height()))); });
        } else {
            row->setCheckable(a->isCheckable());
            row->setChecked(a->isChecked());
            connect(row, &QPushButton::clicked, a, [this, a] {
                a->trigger();
                refresh();
            });
        }
        tab.rows->addWidget(row);
    }
}

}  // namespace sa::app
