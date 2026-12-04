#include "LayersPanel.h"

#include <QAction>
#include <QDir>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "PanelKit.h"
#include "Theme.h"

namespace sa::app {
namespace {

QPixmap toggleDot(bool on, qreal ratio) {
    constexpr int kSide = 22;
    QPixmap dot(QSize(kSide, kSide) * ratio);
    dot.setDevicePixelRatio(ratio);
    dot.fill(Qt::transparent);
    QPainter p(&dot);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF ring(2.0, 2.0, kSide - 4.0, kSide - 4.0);
    if (on) {
        p.setPen(QPen(QColor(0x5F, 0x87, 0x3D), 1.6));
        p.setBrush(theme::kOk);
    } else {
        p.setPen(QPen(QColor(0xA6, 0xA6, 0xA6), 1.6));
        p.setBrush(Qt::NoBrush);
    }
    p.drawEllipse(ring);
    return dot;
}

QLabel* glyph(const QString& name, int px, const QColor& colour) {
    auto* l = new QLabel;
    l->setPixmap(icons::pixmap(name, px, colour));
    l->setFixedSize(px, px);
    return l;
}

// Two lines, a name over a dim detail.
QVBoxLayout* nameAndDetail(QLabel*& name, QLabel*& detail) {
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    name = new QLabel;
    name->setFont(theme::ui(12));
    detail = new QLabel;
    detail->setFont(theme::ui(11));
    detail->setProperty("role", "caption");
    detail->setWordWrap(true);  // Wraps in a narrow pane.
    text->addWidget(name);
    text->addWidget(detail);
    return text;
}

QWidget* holder(QVBoxLayout*& rows) {
    auto* box = new QWidget;
    rows = new QVBoxLayout(box);
    rows->setContentsMargins(6, 0, 6, 0);
    rows->setSpacing(0);
    return box;
}

}  // namespace

LayersPanel::LayersPanel(QWidget* parent) : QWidget(parent) {
    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(0, 0, 0, 12);
    column_->setSpacing(0);
    column_->addStretch(1);  // rows go in above it
}

void LayersPanel::add(QWidget* w) { column_->insertWidget(column_->count() - 1, w); }

void LayersPanel::addGroup(const QString& title, QAction* addAction) {
    // Always shows a plus.
    QToolButton* plus = nullptr;
    if (addAction != nullptr) {
        plus = new QToolButton;
        plus->setProperty("role", "rowAction");
        plus->setIcon(icons::icon(QStringLiteral("add")));
        plus->setIconSize(QSize(theme::kIcon, theme::kIcon));
        plus->setToolTip(addAction->toolTip());
        plus->setFocusPolicy(Qt::TabFocus);
        connect(plus, &QToolButton::clicked, addAction, &QAction::trigger);
    }
    add(kit::sectionHeading(title, plus));
}

void LayersPanel::addLayer(const QString& label, QAction* action, const QString& tooltip, const QString& icon) {
    auto* row = new QPushButton;
    row->setProperty("role", "layer");
    row->setCheckable(true);
    row->setChecked(action->isChecked());
    row->setToolTip(tooltip);
    row->setCursor(Qt::PointingHandCursor);
    row->setFocusPolicy(Qt::TabFocus);
    row->setMinimumHeight(40);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(8, 0, 8, 0);
    line->setSpacing(8);
    auto* box = new QLabel;
    box->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* kind = new QLabel;
    kind->setAttribute(Qt::WA_TransparentForMouseEvents);
    kind->setPixmap(icons::pixmap(icon.isEmpty() ? QStringLiteral("layers") : icon, 22, theme::kIconInk));
    auto* name = new QLabel(QString(label).replace(QStringLiteral("&&"), QStringLiteral("&")));
    name->setAttribute(Qt::WA_TransparentForMouseEvents);
    name->setFont(theme::ui(15));
    line->addWidget(box);
    line->addWidget(kind);
    line->addWidget(name, 1);
    const auto paint = [box](bool on) { box->setPixmap(toggleDot(on, box->devicePixelRatioF())); };
    paint(row->isChecked());
    connect(row, &QPushButton::toggled, box, paint);
    connect(row, &QPushButton::toggled, action, &QAction::setChecked);
    connect(action, &QAction::toggled, row, &QPushButton::setChecked);
    auto* inset = new QWidget;
    auto* outer = new QHBoxLayout(inset);
    outer->setContentsMargins(6, 0, 6, 0);
    outer->addWidget(row);
    add(inset);
}

void LayersPanel::addOpacity(QAction* action, int percent, const std::function<void(int)>& changed) {
    auto* box = new QWidget;
    box->setObjectName(QStringLiteral("LayerTray"));
    box->setAttribute(Qt::WA_StyledBackground);
    auto* line = new QHBoxLayout(box);
    line->setContentsMargins(44, 6, 20, 6);
    line->setSpacing(10);
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setRange(0, 100);
    slider->setValue(percent);
    slider->setToolTip(QStringLiteral("How much of the layer is drawn over the ground"));
    auto* readout = new QLabel(QStringLiteral("%1%").arg(percent));
    readout->setProperty("role", "caption");
    readout->setFont(theme::mono(11));
    readout->setMinimumWidth(QFontMetrics(readout->font()).horizontalAdvance(QStringLiteral("100%")));
    readout->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(slider, &QSlider::valueChanged, box, [readout, changed](int v) {
        readout->setText(QStringLiteral("%1%").arg(v));
        changed(v);
    });
    line->addWidget(kit::caption(QStringLiteral("Opacity")));
    line->addWidget(slider, 1);
    line->addWidget(readout);
    box->setVisible(action->isChecked());
    connect(action, &QAction::toggled, box, &QWidget::setVisible);
    add(box);
}

void LayersPanel::addBasemapPicker(QMenu* basemaps) {
    // The current basemap and a button for the others.
    auto* picker = new kit::ClickRow(QStringLiteral("Picker"));
    picker->setToolTip(QStringLiteral("Change the basemap"));
    auto* line = new QHBoxLayout(picker);
    line->setContentsMargins(0, 0, 4, 0);
    line->setSpacing(8);
    auto* swatch = new QLabel;
    swatch->setObjectName(QStringLiteral("PickerSwatch"));
    swatch->setAttribute(Qt::WA_StyledBackground);
    swatch->setFixedSize(36, 36);
    swatch->setAlignment(Qt::AlignCenter);
    swatch->setPixmap(icons::pixmap(QStringLiteral("public"), 20, theme::kTabActive));
    line->addWidget(swatch);
    line->addLayout(nameAndDetail(basemapName_, basemapDetail_), 1);
    line->addWidget(glyph(QStringLiteral("arrow_drop_down"), 22, theme::kTextDim));
    picker->onClick = [picker, basemaps] { basemaps->popup(picker->mapToGlobal(QPoint(0, picker->height() + 2))); };
    auto* inset = new QWidget;
    auto* insetLine = new QHBoxLayout(inset);
    insetLine->setContentsMargins(10, 2, 10, 4);
    insetLine->addWidget(picker);
    add(inset);
    add(holder(mapArchives_));
}

void LayersPanel::setBasemap(const QString& label, const QString& detail) {
    basemapName_->setText(label);
    basemapName_->setFont(theme::ui(12, QFont::DemiBold));
    basemapDetail_->setText(detail);
    basemapDetail_->setVisible(!detail.isEmpty());
}

void LayersPanel::addElevationSource(const QString& label, const QString& detail) {
    auto* row = new QWidget;
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(16, 4, 14, 4);
    line->setSpacing(10);
    QLabel* name = nullptr;
    QLabel* about = nullptr;
    line->addWidget(glyph(QStringLiteral("landscape"), 18, theme::kTextDim));
    line->addLayout(nameAndDetail(name, about), 1);
    name->setText(label);
    about->setText(detail);
    add(row);
    add(holder(terrainArchives_));
}

void LayersPanel::addArchive(const QString& path, const QString& basemapId, const QString& label,
                             const QString& detail) {
    const bool map = !basemapId.isEmpty();
    QVBoxLayout* rows = map ? mapArchives_ : terrainArchives_;
    if (rows == nullptr || archives_.count(path) != 0) {
        return;
    }
    auto* row = new kit::ClickRow(QStringLiteral("ArchiveRow"));
    row->setToolTip(QStringLiteral("%1\n%2%3")
                        .arg(QDir::toNativeSeparators(path), detail,
                             map ? QStringLiteral("\nClick to use it as the basemap.") : QString()));
    if (map) {
        row->onClick = [this, basemapId] { emit basemapChosen(basemapId); };
    } else {
        row->setCursor(Qt::ArrowCursor);  // a terrain archive acts whenever it is open
    }
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(10, 5, 4, 5);
    line->setSpacing(10);
    QLabel* name = nullptr;
    QLabel* about = nullptr;
    line->addWidget(glyph(map ? QStringLiteral("folder_open") : QStringLiteral("landscape"), 18, theme::kTextDim));
    line->addLayout(nameAndDetail(name, about), 1);
    name->setText(label);
    about->setText(map ? QStringLiteral("Offline map  ·  %1").arg(detail)
                       : QStringLiteral("Terrain archive  ·  %1").arg(detail));
    auto* remove = new QToolButton;
    remove->setProperty("role", "rowAction");
    remove->setIcon(icons::icon(QStringLiteral("close")));
    remove->setIconSize(QSize(theme::kIcon, theme::kIcon));
    remove->setToolTip(QStringLiteral("Remove from the list — the file stays where it is"));
    remove->setFocusPolicy(Qt::TabFocus);
    connect(remove, &QToolButton::clicked, this, [this, path] { emit archiveRemoveRequested(path); });
    line->addWidget(remove, 0, Qt::AlignTop);
    rows->addWidget(row);
    archives_[path] = row;
}

void LayersPanel::addTilesetList() { add(holder(tilesets_)); }

void LayersPanel::addTileset(const QString& uri, const QString& label) {
    if (tilesets_ == nullptr || archives_.count(uri) != 0) {
        return;
    }
    auto* row = new kit::ClickRow(QStringLiteral("ArchiveRow"));
    row->setToolTip(uri);
    row->setCursor(Qt::ArrowCursor);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(10, 5, 4, 5);
    line->setSpacing(10);
    QLabel* name = nullptr;
    QLabel* about = nullptr;
    line->addWidget(glyph(QStringLiteral("apartment"), 18, theme::kTextDim));
    line->addLayout(nameAndDetail(name, about), 1);
    name->setText(label);
    about->setText(QStringLiteral("3D Tiles"));
    auto* remove = new QToolButton;
    remove->setProperty("role", "rowAction");
    remove->setIcon(icons::icon(QStringLiteral("close")));
    remove->setIconSize(QSize(theme::kIcon, theme::kIcon));
    remove->setToolTip(QStringLiteral("Take this tileset off the globe"));
    remove->setFocusPolicy(Qt::TabFocus);
    connect(remove, &QToolButton::clicked, this, [this, uri] { emit archiveRemoveRequested(uri); });
    line->addWidget(remove, 0, Qt::AlignTop);
    tilesets_->addWidget(row);
    archives_[uri] = row;
}

void LayersPanel::removeArchive(const QString& path) {
    const auto found = archives_.find(path);
    if (found == archives_.end()) {
        return;
    }
    found->second->deleteLater();
    archives_.erase(found);
}

}  // namespace sa::app
