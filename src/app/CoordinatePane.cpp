#include "CoordinatePane.h"

#include <QClipboard>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "PanelKit.h"
#include "Theme.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Format.h"
#include "sa/geo/Utm.h"
#include "sa/gis/Geoprocess.h"

namespace sa::app {
namespace {

QToolButton* copyButton(QLabel* source) {
    auto* b = new QToolButton;
    b->setProperty("role", "rowAction");
    b->setIcon(icons::icon(QStringLiteral("content_copy")));
    b->setIconSize(QSize(theme::kIcon, theme::kIcon));
    b->setToolTip(QStringLiteral("Copy"));
    b->setFocusPolicy(Qt::TabFocus);
    QObject::connect(b, &QToolButton::clicked, source, [source] { QGuiApplication::clipboard()->setText(source->text()); });
    return b;
}

}

CoordinatePane::CoordinatePane(QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 12);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Input")));
    auto* inputRow = new QHBoxLayout;
    inputRow->setContentsMargins(14, 0, 14, 0);
    inputRow->setSpacing(6);
    input_ = new QLineEdit;
    input_->setFont(theme::mono(12));
    input_->setPlaceholderText(QStringLiteral("44.428, -110.588 · 12T 514739 4949332 · 12TVR…"));
    input_->setClearButtonEnabled(true);
    inputRow->addWidget(input_, 1);
    auto* pick = new QToolButton;
    pick->setProperty("role", "barTool");
    pick->setIcon(icons::icon(QStringLiteral("my_location")));
    pick->setToolTip(QStringLiteral("Pick a point on the map"));
    pick->setCursor(Qt::PointingHandCursor);
    inputRow->addWidget(pick);
    column->addLayout(inputRow);
    status_ = kit::hint(QStringLiteral("Type a coordinate in any format, or pick one on the map."));
    status_->setContentsMargins(14, 6, 14, 0);
    column->addWidget(status_);

    column->addWidget(kit::sectionHeading(QStringLiteral("Formats")));
    auto* gridBox = new QWidget;
    grid_ = new QGridLayout(gridBox);
    grid_->setContentsMargins(14, 0, 8, 0);
    grid_->setHorizontalSpacing(8);
    grid_->setVerticalSpacing(6);
    const auto addRow = [this](int row, const QString& label, QLabel*& value) {
        grid_->addWidget(kit::caption(label), row, 0);
        value = kit::value(QStringLiteral("—"));
        grid_->addWidget(value, row, 1);
        grid_->addWidget(copyButton(value), row, 2);
    };
    addRow(0, QStringLiteral("DD"), dd_);
    addRow(1, QStringLiteral("DMS"), dms_);
    addRow(2, QStringLiteral("DDM"), ddm_);
    addRow(3, QStringLiteral("UTM"), utm_);
    addRow(4, QStringLiteral("MGRS"), mgrs_);
    grid_->setColumnStretch(1, 1);
    column->addWidget(gridBox);

    column->addWidget(kit::sectionHeading(QStringLiteral("Any coordinate system")));
    auto* crsBox = new QWidget;
    auto* crsColumn = new QVBoxLayout(crsBox);
    crsColumn->setContentsMargins(14, 0, 8, 0);
    crsColumn->setSpacing(6);
    auto* crsRow = new QHBoxLayout;
    crs_ = new QLineEdit(QSettings().value(QStringLiteral("tools/crs"), QStringLiteral("EPSG:3857")).toString());
    crs_->setFont(theme::mono(12));
    crs_->setToolTip(QStringLiteral("An EPSG code, a PROJ string or WKT"));
    crsRow->addWidget(crs_, 1);
    crsColumn->addLayout(crsRow);
    crsName_ = kit::hint(QString());
    crsColumn->addWidget(crsName_);
    auto* projectedRow = new QHBoxLayout;
    projected_ = kit::value(QStringLiteral("—"));
    projectedRow->addWidget(projected_, 1);
    projectedRow->addWidget(copyButton(projected_));
    crsColumn->addLayout(projectedRow);
    column->addWidget(crsBox);

    auto* actions = new QHBoxLayout;
    actions->setContentsMargins(14, 14, 14, 0);
    auto* go = new QPushButton(QStringLiteral("Go To"));
    auto* mark = new QPushButton(QStringLiteral("Add Point"));
    mark->setProperty("role", "primary");
    actions->addWidget(go);
    actions->addWidget(mark);
    actions->addStretch(1);
    column->addLayout(actions);
    column->addStretch(1);

    connect(input_, &QLineEdit::returnPressed, this, &CoordinatePane::convert);
    connect(input_, &QLineEdit::editingFinished, this, &CoordinatePane::convert);
    connect(crs_, &QLineEdit::editingFinished, this, [this] {
        QSettings().setValue(QStringLiteral("tools/crs"), crs_->text().trimmed());
        refreshCustom();
    });
    connect(pick, &QToolButton::clicked, this, [this] {
        if (pickPoint) {
            pickPoint(QStringLiteral("Convert Coordinates: click the map"),
                      [this](const gis::Coord& c) { setPoint(c.lat, c.lon); });
        }
    });
    connect(go, &QPushButton::clicked, this, [this] {
        if (point_ && goTo) {
            goTo(point_->lat, point_->lon);
        }
    });
    connect(mark, &QPushButton::clicked, this, [this] {
        if (point_ && addPoint) {
            addPoint(point_->lat, point_->lon, dd_->text());
        }
    });
}

void CoordinatePane::setPoint(double lat, double lon) {
    input_->setText(QStringLiteral("%1, %2").arg(lat, 0, 'f', 6).arg(lon, 0, 'f', 6));
    convert();
}

void CoordinatePane::convert() {
    const auto parsed = geo::parseCoordinate(input_->text().trimmed().toStdString());
    if (!parsed) {
        if (!input_->text().trimmed().isEmpty()) {
            status_->setText(QStringLiteral("<span style='color:%1'>Not a coordinate this program can read.</span>")
                                 .arg(theme::kDanger.name()));
        }
        return;
    }
    point_ = gis::Coord{parsed->lon, parsed->lat};
    status_->setText(QStringLiteral("Read as %1%2").arg(QString::fromLatin1(geo::kindName(parsed->kind)),
                                                         parsed->swapped ? QStringLiteral(" (longitude first)") : QString()));
    dd_->setText(QString::fromStdString(geo::toDD(parsed->lat, parsed->lon)));
    dms_->setText(QString::fromStdString(geo::toDMS(parsed->lat, parsed->lon)));
    ddm_->setText(QString::fromStdString(geo::toDDM(parsed->lat, parsed->lon)));
    const bool utm = geo::isInsideUtm(parsed->lat);
    utm_->setText(utm ? QString::fromStdString(geo::toUtmString(parsed->lat, parsed->lon)) : QStringLiteral("outside UTM"));
    mgrs_->setText(utm ? QString::fromStdString(geo::toMgrs(parsed->lat, parsed->lon)) : QStringLiteral("outside MGRS"));
    refreshCustom();
}

void CoordinatePane::refreshCustom() {
    const std::string crs = crs_->text().trimmed().toStdString();
    const std::string name = gis::crsName(crs);
    crsName_->setText(name.empty() ? QStringLiteral("Unknown coordinate system") : QString::fromStdString(name));
    if (!point_) {
        return;
    }
    std::string error;
    const auto p = gis::projectPoint(point_->lon, point_->lat, crs, error);
    projected_->setText(p ? QStringLiteral("%1  %2").arg(p->x, 0, 'f', 3).arg(p->y, 0, 'f', 3) : QString::fromStdString(error));
}

}
