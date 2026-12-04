#include "ReportPanes.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QScrollArea>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Icons.h"
#include "Reports.h"
#include "Theme.h"

namespace sa::app {
namespace {

const QColor kSlices[] = {QColor(0x3D, 0x7E, 0xC9), QColor(0x7C, 0xBF, 0x4C), QColor(0xE8, 0xA3, 0x3D), QColor(0xC9, 0x4B, 0x4B),
                          QColor(0x8E, 0x6C, 0xC9), QColor(0x4B, 0xB8, 0xC9), QColor(0xC9, 0xC3, 0x4B), QColor(0x9E, 0x9E, 0x9E)};

QColor slice(std::size_t i) { return kSlices[i % (sizeof kSlices / sizeof kSlices[0])]; }

const reports::ChartBy kChartBys[] = {reports::ChartBy::Importance, reports::ChartBy::Scale, reports::ChartBy::Status,
                                      reports::ChartBy::Type, reports::ChartBy::Callsign};

}  // namespace

ReportChart::ReportChart(reports::ChartBy by, bool pie, QWidget* parent) : QWidget(parent), by_(by), pie_(pie) {
    setMinimumSize(270, 180);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ReportChart::setCounts(std::vector<std::pair<std::string, int>> counts) {
    counts_ = std::move(counts);
    update();
}

QRectF ReportChart::closeRect() const { return QRectF(width() - 24.0, 4.0, 20.0, 20.0); }

void ReportChart::mousePressEvent(QMouseEvent* e) {
    if (closeRect().contains(e->position())) {
        emit closeRequested();
        return;
    }
    QWidget::mousePressEvent(e);
}

void ReportChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.fillRect(frame, theme::kBgPanel);
    p.setPen(QPen(theme::kBorderStrong, 1.0));
    p.drawRect(frame);
    p.setPen(QPen(theme::kText, 1.8, Qt::SolidLine, Qt::RoundCap));
    const QRectF x = closeRect().adjusted(5, 5, -5, -5);
    p.drawLine(x.topLeft(), x.bottomRight());
    p.drawLine(x.topRight(), x.bottomLeft());
    p.setFont(theme::ui(14));
    p.drawText(QRectF(0, 6, width(), 24), Qt::AlignHCenter | Qt::AlignVCenter, QString::fromUtf8(reports::chartLabel(by_).data(),
                                                                                                    static_cast<qsizetype>(reports::chartLabel(by_).size())));
    int total = 0;
    for (const auto& [label, n] : counts_) {
        total += n;
    }
    const QRectF body(10, 36, width() - 20, height() - 46);
    if (total == 0) {
        p.setPen(theme::kTextMuted);
        p.setFont(theme::ui(12));
        p.drawText(body, Qt::AlignCenter, QStringLiteral("No reports"));
        return;
    }
    p.setFont(theme::ui(11));
    const QFontMetricsF fm(p.font());
    double legendW = 0.0;
    for (const auto& [label, n] : counts_) {
        legendW = std::max(legendW, fm.horizontalAdvance(QStringLiteral("%1 (%2)").arg(QString::fromStdString(label)).arg(n)));
    }
    legendW = std::min(legendW + 24.0, body.width() * 0.45);
    const QRectF plot(body.left(), body.top(), body.width() - legendW - 10.0, body.height());
    const QRectF legend(plot.right() + 10.0, body.top(), legendW, std::min(body.height(), 8.0 + 18.0 * static_cast<double>(counts_.size())));
    p.setPen(QPen(theme::kBorderStrong, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(legend);
    for (std::size_t i = 0; i < counts_.size(); ++i) {
        const double y = legend.top() + 4.0 + 18.0 * static_cast<double>(i);
        if (y + 14.0 > legend.bottom()) {
            break;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(slice(i));
        p.drawRect(QRectF(legend.left() + 5.0, y + 3.0, 9.0, 9.0));
        p.setPen(theme::kText);
        p.drawText(QRectF(legend.left() + 18.0, y, legend.width() - 20.0, 16.0), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(QStringLiteral("%1 (%2)").arg(QString::fromStdString(counts_[i].first)).arg(counts_[i].second), Qt::ElideRight,
                                 legend.width() - 22.0));
    }
    if (pie_) {
        const double d = std::min(plot.width(), plot.height()) - 6.0;
        const QRectF circle(plot.center().x() - d / 2.0, plot.center().y() - d / 2.0, d, d);
        double start = 90.0 * 16.0;
        for (std::size_t i = 0; i < counts_.size(); ++i) {
            const double span = -360.0 * 16.0 * counts_[i].second / total;
            QRadialGradient g(circle.center() - QPointF(d * 0.18, d * 0.18), d * 0.75);
            g.setColorAt(0.0, slice(i).lighter(150));
            g.setColorAt(1.0, slice(i).darker(130));
            p.setBrush(g);
            p.setPen(QPen(theme::kBgPanel, 1.0));
            if (counts_.size() == 1) {
                p.drawEllipse(circle);
            } else {
                p.drawPie(circle, static_cast<int>(std::lround(start)), static_cast<int>(std::lround(span)));
            }
            start += span;
        }
        return;
    }
    int most = 1;
    for (const auto& [label, n] : counts_) {
        most = std::max(most, n);
    }
    const double gap = 6.0;
    const double barW = std::max(6.0, (plot.width() - gap * static_cast<double>(counts_.size() + 1)) / static_cast<double>(counts_.size()));
    const double baseY = plot.bottom() - 4.0;
    const double topY = plot.top() + 14.0;
    p.setPen(QPen(theme::kBorderStrong, 1.0));
    p.drawLine(QPointF(plot.left(), baseY), QPointF(plot.right(), baseY));
    for (std::size_t i = 0; i < counts_.size(); ++i) {
        const double h = (baseY - topY) * counts_[i].second / most;
        const QRectF bar(plot.left() + gap + (barW + gap) * static_cast<double>(i), baseY - h, barW, h);
        QLinearGradient g(bar.topLeft(), bar.topRight());
        g.setColorAt(0.0, slice(i).lighter(130));
        g.setColorAt(1.0, slice(i).darker(120));
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRect(bar);
        p.setPen(theme::kText);
        p.drawText(QRectF(bar.left() - 6.0, bar.top() - 15.0, bar.width() + 12.0, 14.0), Qt::AlignCenter, QString::number(counts_[i].second));
    }
}

ReportDashboard::ReportDashboard(Reports* reports, QWidget* parent) : QWidget(parent), reports_(reports) {
    setStyleSheet(QStringLiteral(
        "QToolButton#ReportTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
        "QToolButton#ReportTool:hover { background: #3E3E40; }"
        "QToolButton#ReportFilterToggle { background: transparent; border: none; color: #F1F1F1; padding: 4px 0px; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 6, 0, 0);
    column->setSpacing(6);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(10, 0, 8, 0);
    count_ = new QLabel(QStringLiteral("0 Reports"));
    count_->setFont(theme::ui(19));
    head->addWidget(count_, 1);
    add_ = reportTool(QStringLiteral("add"), QStringLiteral("Create new chart"));
    head->addWidget(add_);
    column->addLayout(head);

    body_ = new QWidget;
    grid_ = new QGridLayout(body_);
    grid_->setContentsMargins(8, 0, 8, 0);
    grid_->setSpacing(8);
    column->addWidget(body_, 1);

    search_ = new QLineEdit;
    search_->setPlaceholderText(QStringLiteral("Filter..."));
    search_->setClearButtonEnabled(true);
    filter_ = new ReportFilterView(reports_);
    filterScroll_ = new QScrollArea;
    filterScroll_->setWidgetResizable(true);
    filterScroll_->setFrameShape(QFrame::NoFrame);
    auto* filterHolder = new QWidget;
    auto* filterColumn = new QVBoxLayout(filterHolder);
    filterColumn->setContentsMargins(0, 0, 4, 0);
    filterColumn->addWidget(search_);
    filterColumn->addWidget(filter_);
    filterColumn->addStretch(1);
    filterScroll_->setWidget(filterHolder);
    filterToggle_ = new QToolButton;
    filterToggle_->setObjectName(QStringLiteral("ReportFilterToggle"));
    filterToggle_->setText(QStringLiteral("Filter"));
    filterToggle_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    filterToggle_->setIcon(icons::icon(QStringLiteral("chevron_right")));
    filterToggle_->setCursor(Qt::PointingHandCursor);

    chartScroll_ = new QScrollArea;
    chartScroll_->setWidgetResizable(true);
    chartScroll_->setFrameShape(QFrame::NoFrame);
    charts_ = new QWidget;
    auto* chartColumn = new QVBoxLayout(charts_);
    chartColumn->setContentsMargins(0, 0, 0, 0);
    chartGrid_ = new QGridLayout;
    chartGrid_->setSpacing(10);
    chartColumn->addLayout(chartGrid_);
    none_ = new QLabel(QStringLiteral("Use + to create a chart of the reports by importance, scale, status, type or callsign."));
    none_->setWordWrap(true);
    none_->setFont(theme::ui(12));
    chartColumn->addWidget(none_);
    chartColumn->addStretch(1);
    chartScroll_->setWidget(charts_);

    connect(filter_, &ReportFilterView::changed, this, &ReportDashboard::refresh);
    connect(search_, &QLineEdit::textChanged, this, &ReportDashboard::refresh);
    connect(filterToggle_, &QToolButton::clicked, this, [this] {
        filterScroll_->setVisible(!filterScroll_->isVisible());
        filterToggle_->setIcon(icons::icon(filterScroll_->isVisible() ? QStringLiteral("keyboard_arrow_down") : QStringLiteral("chevron_right")));
    });
    connect(add_, &QToolButton::clicked, this, &ReportDashboard::showCreate);

    for (const QString& spec : QSettings().value(QStringLiteral("reports/charts")).toStringList()) {
        const int by = spec.section(QLatin1Char(':'), 0, 0).toInt();
        if (by >= 0 && by < 5) {
            addChart(kChartBys[by], spec.section(QLatin1Char(':'), 1) != QLatin1String("bar"), false);
        }
    }
    side_ = true;
    arrange();
    refresh();
}

void ReportDashboard::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    arrange();
}

void ReportDashboard::arrange() {
    const bool side = width() >= 560;
    if (side != side_ || grid_->count() == 0) {
        side_ = side;
        grid_->removeWidget(filterToggle_);
        grid_->removeWidget(filterScroll_);
        grid_->removeWidget(chartScroll_);
        if (side) {
            filterToggle_->hide();
            filterScroll_->show();
            filterScroll_->setFixedWidth(200);
            grid_->addWidget(filterScroll_, 0, 0);
            grid_->addWidget(chartScroll_, 0, 1);
            grid_->setColumnStretch(1, 1);
            grid_->setRowStretch(0, 1);
            grid_->setRowStretch(2, 0);
        } else {
            filterToggle_->show();
            filterScroll_->setMinimumWidth(0);
            filterScroll_->setMaximumWidth(QWIDGETSIZE_MAX);
            filterScroll_->setMaximumHeight(260);
            filterScroll_->hide();
            filterToggle_->setIcon(icons::icon(QStringLiteral("chevron_right")));
            grid_->addWidget(filterToggle_, 0, 0);
            grid_->addWidget(filterScroll_, 1, 0);
            grid_->addWidget(chartScroll_, 2, 0);
            grid_->setColumnStretch(1, 0);
            grid_->setRowStretch(0, 0);
            grid_->setRowStretch(2, 1);
        }
        if (side) {
            filterScroll_->setMaximumHeight(QWIDGETSIZE_MAX);
        }
    }
    while (chartGrid_->count() > 0) {
        chartGrid_->takeAt(0);
    }
    const int available = side ? width() - 230 : width() - 20;
    const int columns = std::max(1, available / 300);
    for (std::size_t i = 0; i < list_.size(); ++i) {
        chartGrid_->addWidget(list_[i], static_cast<int>(i) / columns, static_cast<int>(i) % columns);
    }
    none_->setVisible(list_.empty());
}

void ReportDashboard::addChart(reports::ChartBy by, bool pie, bool save) {
    auto* chart = new ReportChart(by, pie);
    list_.push_back(chart);
    connect(chart, &ReportChart::closeRequested, this, [this, chart] {
        list_.erase(std::remove(list_.begin(), list_.end(), chart), list_.end());
        chart->deleteLater();
        saveCharts();
        arrange();
    });
    if (save) {
        saveCharts();
        arrange();
        refresh();
    }
}

void ReportDashboard::saveCharts() const {
    QStringList specs;
    for (const ReportChart* c : list_) {
        const int by = static_cast<int>(std::find(std::begin(kChartBys), std::end(kChartBys), c->by()) - std::begin(kChartBys));
        specs << QStringLiteral("%1:%2").arg(by).arg(c->pie() ? QStringLiteral("pie") : QStringLiteral("bar"));
    }
    QSettings().setValue(QStringLiteral("reports/charts"), specs);
}

void ReportDashboard::showCreate() {
    auto* content = new QWidget;
    auto* col = new QVBoxLayout(content);
    col->setContentsMargins(4, 4, 4, 4);
    col->addWidget(new QLabel(QStringLiteral("Chart by:")));
    auto* by = new QComboBox;
    for (const reports::ChartBy b : kChartBys) {
        by->addItem(QString::fromUtf8(reports::chartLabel(b).data(), static_cast<qsizetype>(reports::chartLabel(b).size())));
    }
    col->addWidget(by);
    col->addWidget(new QLabel(QStringLiteral("Chart type:")));
    auto* kind = new QComboBox;
    kind->addItem(QStringLiteral("Pie chart"));
    kind->addItem(QStringLiteral("Bar chart"));
    col->addWidget(kind);
    auto* create = new QPushButton(QStringLiteral("Create"));
    create->setObjectName(QStringLiteral("MapDialogButton"));
    create->setMinimumHeight(28);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(create);
    col->addLayout(row);
    QWidget* popup = popupFrame(this, content);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setMinimumWidth(170);
    connect(create, &QPushButton::clicked, popup, [this, popup, by, kind] {
        addChart(kChartBys[std::clamp(by->currentIndex(), 0, 4)], kind->currentIndex() == 0, true);
        popup->close();
    });
    popup->adjustSize();
    const QPoint below = add_->mapToGlobal(QPoint(add_->width(), add_->height() + 2));
    popup->move(below.x() - popup->width(), below.y());
    popup->show();
}

void ReportDashboard::refresh() {
    filter_->refreshChoices();
    const reports::Filter f = filter_->filter(search_->text());
    std::vector<reports::Report> shown;
    for (reports::Report& r : reports_->all()) {
        if (reports::matches(r, f)) {
            shown.push_back(std::move(r));
        }
    }
    count_->setText(QStringLiteral("%1 Reports").arg(shown.size()));
    for (ReportChart* c : list_) {
        c->setCounts(reports::tally(shown, c->by()));
    }
}

}  // namespace sa::app
