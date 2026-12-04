#include "MainWindow.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimeZone>
#include <QVBoxLayout>

#include <string>

#include "ShellSettings.h"
#ifdef SA_HAS_ENGINE
#include "GlobeView.h"
#include "sa/terrain/TerrainCompute.h"
#endif

namespace sa::app {

#ifdef SA_HAS_ENGINE
namespace {

constexpr qint64 kHourMs = 3600000;
constexpr qint64 kDayMs = 24 * kHourMs;

qint64 chosenSunTime() {
    const qint64 stored = QSettings().value(keys::kSunShadeTime, 0).toLongLong();
    return stored > 0 ? stored : QDateTime::currentMSecsSinceEpoch();
}

qint64 roundedToMinute(qint64 ms) { return ((ms + 30000) / 60000) * 60000; }

terrain::TerrainBands storedBands() {
    const std::string text = QSettings().value(keys::kTerrainBandsSpec).toString().toStdString();
    if (const auto bands = terrain::decodeBands(text)) {
        return *bands;
    }
    return terrain::bandPreset(terrain::BandVariable::Elevation);
}

}

void MainWindow::applySunShade() {
    canvas_->setSunShade(actSunShade_->isChecked(), static_cast<double>(roundedToMinute(chosenSunTime())));
}

void MainWindow::applyTerrainBands() {
    canvas_->setTintLegendFeet(!actMetric_->isChecked());
    canvas_->setTerrainBands(actTerrainBands_->isChecked(), terrain::encodeBands(storedBands()));
}

QWidget* MainWindow::sunShadeControls() {
    auto* box = new QWidget;
    box->setObjectName(QStringLiteral("LayerTray"));
    box->setAttribute(Qt::WA_StyledBackground);
    auto* stack = new QVBoxLayout(box);
    stack->setContentsMargins(44, 0, 20, 8);
    stack->setSpacing(4);
    auto* row = new QHBoxLayout;
    row->setSpacing(0);
    auto* earlier = new QPushButton(QStringLiteral("−1 h"));
    auto* when = new QDateTimeEdit;
    when->setTimeZone(QTimeZone::LocalTime);
    when->setDisplayFormat(QStringLiteral("d MMM yyyy HH:mm"));
    when->setDateTime(QDateTime::fromMSecsSinceEpoch(chosenSunTime()));
    when->setToolTip(QStringLiteral("The moment to light the terrain for, in local time"));
    auto* later = new QPushButton(QStringLiteral("+1 h"));
    auto* nextDay = new QPushButton(QStringLiteral("+1 d"));
    auto* now = new QPushButton(QStringLiteral("Now"));
    for (QPushButton* b : {earlier, later, nextDay, now}) {
        b->setProperty("role", "segment");
        row->addWidget(b, 1);
    }
    stack->addWidget(when);
    stack->addLayout(row);
    const auto store = [this, when](qint64 ms) {
        remember(QString(keys::kSunShadeTime), ms);
        const QSignalBlocker quiet(when);
        when->setDateTime(QDateTime::fromMSecsSinceEpoch(ms > 0 ? ms : QDateTime::currentMSecsSinceEpoch()));
        applySunShade();
    };
    connect(earlier, &QPushButton::clicked, this, [store] { store(chosenSunTime() - kHourMs); });
    connect(later, &QPushButton::clicked, this, [store] { store(chosenSunTime() + kHourMs); });
    connect(nextDay, &QPushButton::clicked, this, [store] { store(chosenSunTime() + kDayMs); });
    connect(now, &QPushButton::clicked, this, [store] { store(0); });
    connect(when, &QDateTimeEdit::dateTimeChanged, this,
            [store](const QDateTime& t) { store(t.toMSecsSinceEpoch()); });
    return box;
}

QWidget* MainWindow::terrainBandControls() {
    auto* box = new QWidget;
    box->setObjectName(QStringLiteral("LayerTray"));
    box->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(44, 0, 20, 8);
    row->setSpacing(4);
    auto* preset = new QComboBox;
    preset->addItem(QStringLiteral("Elevation bands"), static_cast<int>(terrain::BandVariable::Elevation));
    preset->addItem(QStringLiteral("Slope bands"), static_cast<int>(terrain::BandVariable::Slope));
    preset->addItem(QStringLiteral("Aspect (N / E / S / W)"), static_cast<int>(terrain::BandVariable::Aspect));
    preset->setCurrentIndex(preset->findData(static_cast<int>(storedBands().variable)));
    auto* edit = new QPushButton(QStringLiteral("Edit bands…"));
    row->addWidget(preset, 1);
    row->addWidget(edit);
    connect(preset, &QComboBox::activated, this, [this, preset](int index) {
        const auto v = static_cast<terrain::BandVariable>(preset->itemData(index).toInt());
        remember(QString(keys::kTerrainBandsSpec), QString::fromStdString(terrain::encodeBands(terrain::bandPreset(v))));
        applyTerrainBands();
    });
    connect(edit, &QPushButton::clicked, this, [this] {
        const terrain::TerrainBands cfg = storedBands();
        const bool feet = !actMetric_->isChecked();
        const QString unit = QString::fromStdString(terrain::bandUnit(cfg.variable, feet));
        bool ok = false;
        const QString answer = QInputDialog::getMultiLineText(
            this, QStringLiteral("Terrain coloring bands"),
            QStringLiteral("Bands separated by ; as from-to color (%1), e.g. 0-1000 #1a9850; 1000-2000 #fee08b").arg(unit),
            QString::fromStdString(terrain::formatBands(cfg, feet)), &ok);
        if (!ok) {
            return;
        }
        const auto parsed = terrain::parseBands(answer.toStdString(), cfg.variable, feet);
        if (!parsed) {
            QMessageBox::information(this, QStringLiteral("Terrain coloring"),
                                     QStringLiteral("No bands understood — use lines like 0-1000 #1a9850"));
            return;
        }
        remember(QString(keys::kTerrainBandsSpec), QString::fromStdString(terrain::encodeBands(*parsed)));
        applyTerrainBands();
    });
    return box;
}

#else

void MainWindow::applySunShade() {}

void MainWindow::applyTerrainBands() {}

QWidget* MainWindow::sunShadeControls() { return new QWidget; }

QWidget* MainWindow::terrainBandControls() { return new QWidget; }

#endif

}
