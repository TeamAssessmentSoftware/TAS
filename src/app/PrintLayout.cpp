#include "Icons.h"
#include "Product.h"
#include "PrintLayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "GisDocument.h"
#include "GisMap.h"
#include "GlobeView.h"
#include "sa/geo/Utm.h"

namespace sa::app {

namespace {

QPageSize pageSizeFor(const QString& paper) {
    if (paper.startsWith(QStringLiteral("Arch C"))) {
        return QPageSize(QPageSize::ArchC);
    }
    if (paper.startsWith(QStringLiteral("Arch D"))) {
        return QPageSize(QPageSize::ArchD);
    }
    if (paper == QStringLiteral("A2")) {
        return QPageSize(QPageSize::A2);
    }
    if (paper == QStringLiteral("A1")) {
        return QPageSize(QPageSize::A1);
    }
    if (paper == QStringLiteral("A0")) {
        return QPageSize(QPageSize::A0);
    }
    if (paper == QStringLiteral("A3")) {
        return QPageSize(QPageSize::A3);
    }
    if (paper == QStringLiteral("A4")) {
        return QPageSize(QPageSize::A4);
    }
    if (paper == QStringLiteral("Tabloid")) {
        return QPageSize(QPageSize::Tabloid);
    }
    return QPageSize(QPageSize::Letter);
}

double niceLength(double metres) {
    const double p = std::pow(10.0, std::floor(std::log10(metres)));
    const double f = metres / p;
    const double step = f >= 5.0 ? 5.0 : f >= 2.0 ? 2.0 : 1.0;
    return step * p;
}

QString lengthText(double metres, bool metric) {
    if (metric) {
        return metres >= 1000.0 ? QStringLiteral("%1 km").arg(metres / 1000.0) : QStringLiteral("%1 m").arg(metres);
    }
    const double feet = metres / 0.3048;
    return feet >= 5280.0 ? QStringLiteral("%1 mi").arg(feet / 5280.0) : QStringLiteral("%1 ft").arg(std::round(feet));
}

void drawScaleBar(QPainter& p, const QRectF& area, double metresPerUnit, bool metric) {
    if (metresPerUnit <= 0.0) {
        return;
    }
    const double target = area.width() * metresPerUnit;
    double length = 0.0;
    if (metric) {
        length = niceLength(target);
    } else {
        const double feet = target / 0.3048;
        length = (feet >= 5280.0 ? niceLength(feet / 5280.0) * 5280.0 : niceLength(feet)) * 0.3048;
    }
    const double w = length / metresPerUnit;
    const double h = area.height() * 0.28;
    const QPointF o(area.left(), area.bottom() - h);
    const double pad = area.height() * 0.2;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 215));
    p.drawRoundedRect(QRectF(area.left() - pad, area.top() - pad * 0.5, w + pad * 2.0 + area.height() * 0.8,
                             area.height() + pad),
                      pad, pad);
    for (int i = 0; i < 4; ++i) {
        p.fillRect(QRectF(o.x() + w * i / 4.0, o.y(), w / 4.0, h), i % 2 == 0 ? Qt::black : Qt::white);
    }
    p.setPen(QPen(Qt::black, h * 0.08));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(o, QSizeF(w, h)));
    p.drawText(QRectF(o.x(), area.top(), w * 2.0, area.height() - h), Qt::AlignLeft | Qt::AlignBottom,
               QStringLiteral("0"));
    p.drawText(QRectF(o.x() + w - area.width(), area.top(), area.width() * 2.0, area.height() - h),
               Qt::AlignHCenter | Qt::AlignBottom, lengthText(length, metric));

}

void drawNorthArrow(QPainter& p, const QRectF& box, double headingDeg) {
    p.save();
    p.translate(box.center());
    p.rotate(-headingDeg);
    const double r = std::min(box.width(), box.height()) * 0.42;
    QPainterPath left;
    left.moveTo(0, -r);
    left.lineTo(-r * 0.45, r * 0.6);
    left.lineTo(0, r * 0.3);
    left.closeSubpath();
    QPainterPath right;
    right.moveTo(0, -r);
    right.lineTo(r * 0.45, r * 0.6);
    right.lineTo(0, r * 0.3);
    right.closeSubpath();
    p.setPen(QPen(Qt::black, r * 0.05));
    p.setBrush(Qt::black);
    p.drawPath(left);
    p.setBrush(Qt::white);
    p.drawPath(right);
    QFont f = p.font();
    f.setBold(true);
    p.setFont(f);
    p.setPen(Qt::black);
    p.drawText(QRectF(-r, -r * 2.1, r * 2.0, r), Qt::AlignCenter, QStringLiteral("N"));
    p.restore();
}

}

bool renderLayout(const QString& path, GlobeView* globe, GisDocument* document, GisMap* map, const QString& title,
                  const QString& notes, const QString& paper, bool landscape, bool legend) {
    const QImage image = globe->grabMap();
    if (image.isNull()) {
        return false;
    }
    QPdfWriter writer(path);
    writer.setTitle(title);
    writer.setCreator(QStringLiteral(SA_PRODUCT_NAME));
    writer.setResolution(300);
    writer.setPageSize(pageSizeFor(paper));
    writer.setPageOrientation(landscape ? QPageLayout::Landscape : QPageLayout::Portrait);
    writer.setPageMargins(QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter);
    QPainter p(&writer);
    if (!p.isActive()) {
        return false;
    }
    const double mm = writer.resolution() / 25.4;
    const QRectF page(0, 0, writer.width(), writer.height());

    QFont titleFont(QStringLiteral("Atkinson Hyperlegible"));
    titleFont.setPixelSize(int(7.5 * mm));
    titleFont.setBold(true);
    QFont body(QStringLiteral("Atkinson Hyperlegible"));
    body.setPixelSize(int(2.8 * mm));
    QFont small(QStringLiteral("Atkinson Hyperlegible"));
    small.setPixelSize(int(2.2 * mm));

    p.setFont(titleFont);
    p.setPen(Qt::black);
    const QRectF titleBox(page.left(), page.top(), page.width(), 11 * mm);
    p.drawText(titleBox, Qt::AlignLeft | Qt::AlignVCenter, title);

    std::vector<std::pair<QString, std::vector<LegendEntry>>> blocks;
    if (legend) {
        for (const GisLayer* layer : document->topFirst()) {
            if (!layer->visible || layer->data.geomType == gis::GeomType::None) {
                continue;
            }
            std::vector<LegendEntry> entries;
            if (layer->style.renderer != RendererKind::Single && !layer->isRaster()) {
                entries = map->legend(*layer);
            }
            if (entries.empty()) {
                LegendEntry e;
                e.stroke = layer->style.symbol.stroke;
                e.fill = layer->style.symbol.fill;
                e.type = layer->data.geomType;
                e.shape = layer->style.symbol.shape;
                entries.push_back(e);
            }
            blocks.emplace_back(layer->name, std::move(entries));
        }
    }
    const double footerH = 16 * mm;
    const double legendW = blocks.empty() ? 0.0 : 55 * mm;
    const QRectF frame(page.left(), titleBox.bottom() + 2 * mm, page.width() - legendW - (legendW > 0 ? 4 * mm : 0),
                       page.height() - titleBox.height() - 2 * mm - footerH - 3 * mm);

    const QSizeF fitted = QSizeF(image.size()).scaled(frame.size(), Qt::KeepAspectRatioByExpanding);
    const double scale = fitted.width() / image.width();
    const QRectF source((fitted.width() - frame.width()) / 2.0 / scale, (fitted.height() - frame.height()) / 2.0 / scale,
                        frame.width() / scale, frame.height() / scale);
    p.drawImage(frame, image, source);
    p.setPen(QPen(Qt::black, 0.35 * mm));
    p.setBrush(Qt::NoBrush);
    p.drawRect(frame);

    const QRectF arrowBox(frame.right() - 16 * mm, frame.top() + 3 * mm, 13 * mm, 17 * mm);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 215));
    p.drawRoundedRect(arrowBox, 1.5 * mm, 1.5 * mm);
    p.setFont(body);
    drawNorthArrow(p, arrowBox.adjusted(0, 4 * mm, 0, 0), globe->headingDeg());

    const double dpr = image.devicePixelRatio() > 0 ? image.devicePixelRatio() : 1.0;
    const double metresPerUnit = globe->metresPerPixel() / dpr / scale;
    const QRectF scaleBox(frame.left() + 4 * mm, frame.bottom() - 12 * mm, 45 * mm, 8 * mm);
    p.setFont(small);

    drawScaleBar(p, scaleBox, metresPerUnit, globe->metricUnits());

    if (!blocks.empty()) {
        const QRectF box(frame.right() + 4 * mm, frame.top(), legendW, frame.height());
        p.setPen(QPen(Qt::black, 0.25 * mm));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        double y = box.top() + 3 * mm;
        QFont heading = body;
        heading.setBold(true);
        p.setFont(heading);
        p.drawText(QRectF(box.left() + 3 * mm, y, box.width() - 6 * mm, 5 * mm), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Legend"));
        y += 7 * mm;
        const double sw = 5 * mm;
        for (const auto& [name, entries] : blocks) {
            if (y > box.bottom() - 8 * mm) {
                break;
            }
            p.setFont(heading);
            p.drawText(QRectF(box.left() + 3 * mm, y, box.width() - 6 * mm, 4.5 * mm), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(name, Qt::ElideRight, int(box.width() - 6 * mm)));
            y += 5 * mm;
            p.setFont(small);
            for (const LegendEntry& e : entries) {
                if (y > box.bottom() - 6 * mm) {
                    break;
                }
                Symbol s;
                s.stroke = e.stroke;
                s.fill = e.fill;
                s.shape = e.shape;
                const QImage swatch = GisMap::symbolImage(s, e.type, e.type == gis::GeomType::Point ? 14 : 64);
                p.drawImage(QRectF(box.left() + 4 * mm, y, sw, sw), swatch);
                if (!e.label.isEmpty()) {
                    p.drawText(QRectF(box.left() + 4 * mm + sw + 2 * mm, y, box.width() - sw - 10 * mm, sw),
                               Qt::AlignLeft | Qt::AlignVCenter,
                               p.fontMetrics().elidedText(e.label, Qt::ElideRight, int(box.width() - sw - 10 * mm)));
                }
                y += sw + 1.2 * mm;
            }
            y += 2 * mm;
        }
    }

    const QRectF footer(page.left(), frame.bottom() + 3 * mm, page.width(), footerH);
    const double lat = globe->centreLat();
    const double lon = globe->centreLon();
    const QString centre = QStringLiteral("Center %1°, %2°   UTM %3   MGRS %4")
                               .arg(lat, 0, 'f', 5)
                               .arg(lon, 0, 'f', 5)
                               .arg(QString::fromStdString(geo::toUtmString(lat, lon)),
                                    QString::fromStdString(geo::toMgrs(lat, lon)));
    const QString when = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm t"));
    p.setPen(Qt::black);
    p.setFont(body);
    p.drawText(QRectF(footer.left(), footer.top(), footer.width() * 0.7, 5 * mm), Qt::AlignLeft | Qt::AlignVCenter, centre);
    p.drawText(QRectF(footer.left() + footer.width() * 0.5, footer.top(), footer.width() * 0.5, 5 * mm),
               Qt::AlignRight | Qt::AlignVCenter, when);
    p.setFont(small);
    p.setPen(QColor(60, 60, 60));
    QString lower = notes.trimmed();
    const QString credit = globe->attribution().trimmed();
    if (!credit.isEmpty()) {
        lower += (lower.isEmpty() ? QString() : QStringLiteral("\n")) + credit;
    }
    p.drawText(QRectF(footer.left(), footer.top() + 5.5 * mm, footer.width(), footer.height() - 5.5 * mm),
               Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, lower);
    return p.end();
}

void showPrintDialog(QWidget* parent, GlobeView* globe, GisDocument* document, GisMap* map,
                     const std::function<void(const QString&)>& notify) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("Print Layout"));
    dialog.setMinimumWidth(420);
    auto* column = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    column->addLayout(form);
    QSettings settings;
    auto* title = new QLineEdit(settings.value(QStringLiteral("print/title"), QStringLiteral("Map")).toString());
    form->addRow(QStringLiteral("Title"), title);
    auto* paper = new QComboBox;
    paper->addItems({QStringLiteral("Letter"), QStringLiteral("A4"), QStringLiteral("Tabloid"), QStringLiteral("A3"),
                     QStringLiteral("Arch C (18 × 24 in)"), QStringLiteral("Arch D (24 × 36 in)"), QStringLiteral("A2"),
                     QStringLiteral("A1"), QStringLiteral("A0")});
    paper->setCurrentText(settings.value(QStringLiteral("print/paper"), QStringLiteral("Letter")).toString());
    form->addRow(QStringLiteral("Paper"), paper);
    auto* orientation = new QComboBox;
    orientation->addItems({QStringLiteral("Landscape"), QStringLiteral("Portrait")});
    orientation->setCurrentText(settings.value(QStringLiteral("print/orientation"), QStringLiteral("Landscape")).toString());
    form->addRow(QStringLiteral("Orientation"), orientation);
    auto* legend = new QCheckBox(QStringLiteral("Include a legend of the visible layers"));
    legend->setIcon(icons::icon(QStringLiteral("legend_toggle")));
    legend->setChecked(settings.value(QStringLiteral("print/legend"), true).toBool());
    form->addRow(QString(), legend);
    auto* notes = new QPlainTextEdit;
    notes->setPlaceholderText(QStringLiteral("Notes printed under the map"));
    notes->setFixedHeight(70);
    form->addRow(QStringLiteral("Notes"), notes);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    column->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    settings.setValue(QStringLiteral("print/title"), title->text());
    settings.setValue(QStringLiteral("print/paper"), paper->currentText());
    settings.setValue(QStringLiteral("print/orientation"), orientation->currentText());
    settings.setValue(QStringLiteral("print/legend"), legend->isChecked());
    QString stem = title->text().trimmed();
    stem.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _-]")), QString());
    const QString path = QFileDialog::getSaveFileName(
        parent, QStringLiteral("Save Layout"), QDir::home().filePath((stem.isEmpty() ? QStringLiteral("map") : stem) + ".pdf"),
        QStringLiteral("PDF document (*.pdf)"));
    if (path.isEmpty()) {
        return;
    }
    if (renderLayout(path, globe, document, map, title->text(), notes->toPlainText(), paper->currentText(),
                     orientation->currentIndex() == 0, legend->isChecked())) {
        notify(QStringLiteral("Saved the layout to %1").arg(QDir::toNativeSeparators(path)));
    } else {
        notify(QStringLiteral("The layout could not be saved."));
    }
}

}
