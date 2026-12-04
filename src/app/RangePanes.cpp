#include "RangePanes.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "ColourButton.h"
#include "Icons.h"
#include "MapRadial.h"
#include "ReportPanes.h"
#include "Theme.h"
#include "sa/geo/Measure.h"

namespace sa::app {
namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

const char* kPaneStyle =
    "QToolButton#ReportTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
    "QToolButton#ReportTool:hover { background: #3E3E40; }"
    "QToolButton#ReportTool:disabled { background: #3A3A3C; border-color: #3F3F46; }"
    "QToolButton#RangeRowTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
    "QToolButton#RangeRowTool:hover { background: #3E3E40; }"
    "QPushButton#RangePick { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; padding: 6px 8px; color: #F1F1F1; text-align: left; }"
    "QPushButton#RangePick:hover { background: #3E3E40; }"
    "QPushButton#RangeWide { background: #000000; border: 1px solid #9E9E9E; border-radius: 3px; padding: 8px; color: #F1F1F1; }"
    "QPushButton#RangeWide:hover { background: #3E3E40; }"
    "QPushButton#RangeWide:disabled { color: #656568; border-color: #3F3F46; }";

QLabel* text(const QString& value, int px = 12, const QColor& ink = theme::kText, QFont::Weight weight = QFont::Normal) {
    auto* l = new QLabel(value);
    l->setFont(theme::ui(px, weight));
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, ink);
    l->setPalette(p);
    return l;
}

QToolButton* rowTool(const QString& icon, const QString& tip, const QColor& ink = theme::kText) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("RangeRowTool"));
    b->setIcon(icons::icon(icon, ink, ink, theme::kTextDisabled));
    b->setIconSize(QSize(20, 20));
    b->setFixedSize(30, 30);
    b->setToolTip(tip);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

QPushButton* wide(const QString& label) {
    auto* b = new QPushButton(label);
    b->setObjectName(QStringLiteral("RangeWide"));
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);
    return b;
}

QWidget* toolbar(QHBoxLayout*& row) {
    auto* bar = new QWidget;
    row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 6, 6, 6);
    row->setSpacing(6);
    return bar;
}

QFrame* rule() {
    auto* line = new QFrame;
    line->setFixedHeight(1);
    line->setStyleSheet(QStringLiteral("background: #3F3F46;"));
    return line;
}

void clearLayout(QVBoxLayout* layout, int keep) {
    while (layout->count() > keep) {
        QLayoutItem* item = layout->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
}

}  // namespace

BloodhoundWidget::BloodhoundWidget(QWidget* map) : QWidget(map) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    map->installEventFilter(this);
    hide();
}

void BloodhoundWidget::showLines(const QStringList& lines, bool flashing, const QColor& flash) {
    lines_ = lines;
    flashing_ = flashing;
    flash_ = flash;
    if (lines_.isEmpty()) {
        hide();
        return;
    }
    const QFontMetrics fm(theme::ui(14));
    int width = 0;
    for (const QString& line : lines_) {
        width = std::max(width, fm.horizontalAdvance(line));
    }
    resize(width + 16, static_cast<int>(lines_.size()) * (fm.height() + 1) + 10);
    place();
    show();
    raise();
    update();
}

void BloodhoundWidget::place() {
    if (parentWidget() != nullptr) {
        move(6, parentWidget()->height() - height() - 38);
    }
}

bool BloodhoundWidget::eventFilter(QObject* watched, QEvent* e) {
    if (watched == parentWidget() && e->type() == QEvent::Resize) {
        place();
    }
    return QWidget::eventFilter(watched, e);
}

void BloodhoundWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(flashing_ ? QPen(flash_, 2.0) : Qt::NoPen);
    p.setBrush(flashing_ ? QColor(flash_.red(), flash_.green(), flash_.blue(), 90) : QColor(0x1C, 0x1C, 0x1E, 225));
    p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 4.0, 4.0);
    p.setFont(theme::ui(14));
    p.setPen(QColor(0x5C, 0xFF, 0x5C));
    const QFontMetrics fm(p.font());
    int y = 5;
    for (const QString& line : lines_) {
        p.drawText(QRect(8, y, width() - 12, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, line);
        y += fm.height() + 1;
    }
}

CompassWindow::CompassWindow(RangeTools* tools, int hound, QWidget* parent) : QWidget(parent, Qt::Tool), tools_(tools), hound_(hound) {
    setWindowTitle(QStringLiteral("Bloodhound Compass"));
    resize(300, 340);
    setAutoFillBackground(true);
    QPalette p = palette();
    p.setColor(QPalette::Window, theme::kBgPanel);
    setPalette(p);
}

void CompassWindow::setHound(int hound) {
    hound_ = hound;
    update();
}

void CompassWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const RangeTools::Hound* h = nullptr;
    for (const RangeTools::Hound& candidate : tools_->hounds()) {
        if (candidate.id == hound_ || h == nullptr) {
            h = &candidate;
        }
    }
    const double side = std::min(width(), height() - 70) - 30.0;
    const QPointF c(width() / 2.0, 15.0 + side / 2.0);
    const double r = side / 2.0;
    p.setPen(QPen(theme::kText, 2.0));
    p.setBrush(QColor(0x1E, 0x1E, 0x1E));
    p.drawEllipse(c, r, r);
    p.setFont(theme::ui(13, QFont::Bold));
    for (int i = 0; i < 360; i += 10) {
        const double a = (i - 90.0) * 3.14159265358979323846 / 180.0;
        const double inner = i % 30 == 0 ? r - 14 : r - 7;
        p.setPen(QPen(theme::kText, i % 30 == 0 ? 2.0 : 1.0));
        p.drawLine(QPointF(c.x() + std::cos(a) * inner, c.y() + std::sin(a) * inner), QPointF(c.x() + std::cos(a) * r, c.y() + std::sin(a) * r));
    }
    const char* cardinals[] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; ++i) {
        const double a = (i * 90.0 - 90.0) * 3.14159265358979323846 / 180.0;
        const QPointF at(c.x() + std::cos(a) * (r - 28), c.y() + std::sin(a) * (r - 28));
        p.setPen(i == 0 ? QColor(0xFF, 0x2D, 0x2D) : theme::kText);
        p.drawText(QRectF(at.x() - 12, at.y() - 10, 24, 20), Qt::AlignCenter, QString::fromLatin1(cardinals[i]));
    }
    if (h == nullptr || !h->reading || !h->fromAt) {
        p.setPen(theme::kTextMuted);
        p.setFont(theme::ui(13));
        p.drawText(QRectF(0, height() - 60, width(), 50), Qt::AlignCenter, QStringLiteral("No bloodhound"));
        return;
    }
    const double magnetic = nav::fromTrue(h->reading->bearingTrueDeg, nav::AngleUnit::Degrees, nav::NorthRef::Magnetic, h->fromAt->lat,
                                          h->fromAt->lon);
    const double a = (magnetic - 90.0) * 3.14159265358979323846 / 180.0;
    const QColor colour = tools_->bandColour(*h);
    QPainterPath needle;
    const QPointF tip(c.x() + std::cos(a) * (r - 18), c.y() + std::sin(a) * (r - 18));
    const QPointF left(c.x() + std::cos(a + 2.7) * 18, c.y() + std::sin(a + 2.7) * 18);
    const QPointF right(c.x() + std::cos(a - 2.7) * 18, c.y() + std::sin(a - 2.7) * 18);
    needle.moveTo(tip);
    needle.lineTo(left);
    needle.lineTo(c);
    needle.lineTo(right);
    needle.closeSubpath();
    p.setPen(QPen(Qt::black, 1.0));
    p.setBrush(colour);
    p.drawPath(needle);
    p.setPen(theme::kText);
    p.setFont(theme::ui(14, QFont::Bold));
    p.drawText(QRectF(0, height() - 62, width(), 22), Qt::AlignCenter, tools_->refName(h->to));
    p.setFont(theme::ui(13));
    p.drawText(QRectF(0, height() - 38, width(), 22), Qt::AlignCenter, tools_->readingText(*h));
}

BloodhoundPane::BloodhoundPane(RangeTools* tools, QWidget* parent) : QWidget(parent), tools_(tools) {
    setStyleSheet(QString::fromLatin1(kPaneStyle));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    QHBoxLayout* bar = nullptr;
    column->addWidget(toolbar(bar));
    count_ = text(QString(), 13);
    bar->addWidget(count_);
    bar->addStretch(1);
    auto* add = reportTool(QStringLiteral("add"), QStringLiteral("Setup Bloodhound"));
    auto* compass = reportTool(QStringLiteral("explore"), QStringLiteral("Compass"));
    auto* prefs = reportTool(QStringLiteral("settings"), QStringLiteral("Adjust Bloodhound Preferences"));
    bar->addWidget(add);
    bar->addWidget(compass);
    bar->addWidget(prefs);
    column->addWidget(rule());
    pages_ = new QStackedWidget;
    column->addWidget(pages_, 1);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* listBody = new QWidget;
    list_ = new QVBoxLayout(listBody);
    list_->setContentsMargins(6, 6, 6, 6);
    list_->setSpacing(6);
    list_->addStretch(1);
    scroll->setWidget(listBody);
    pages_->addWidget(scroll);

    auto* setup = new QWidget;
    auto* form = new QVBoxLayout(setup);
    form->setContentsMargins(8, 8, 8, 8);
    form->setSpacing(6);
    form->addWidget(text(QStringLiteral("Setup Bloodhound"), 15, theme::kText, QFont::DemiBold));
    form->addWidget(text(QStringLiteral("From:"), 12, theme::kTextDim));
    fromButton_ = new QPushButton;
    fromButton_->setObjectName(QStringLiteral("RangePick"));
    fromButton_->setCursor(Qt::PointingHandCursor);
    form->addWidget(fromButton_);
    auto* swap = new QPushButton(QStringLiteral("Swap endpoints"));
    swap->setObjectName(QStringLiteral("RangePick"));
    swap->setIcon(icons::icon(QStringLiteral("swap_vert"), theme::kText, theme::kText, theme::kText));
    swap->setCursor(Qt::PointingHandCursor);
    form->addWidget(swap, 0, Qt::AlignLeft);
    form->addWidget(text(QStringLiteral("To:"), 12, theme::kTextDim));
    toButton_ = new QPushButton;
    toButton_->setObjectName(QStringLiteral("RangePick"));
    toButton_->setCursor(Qt::PointingHandCursor);
    form->addWidget(toButton_);
    form->addStretch(1);
    auto* actions = new QHBoxLayout;
    start_ = wide(QStringLiteral("Start"));
    auto* cancel = wide(QStringLiteral("Cancel"));
    actions->addWidget(start_, 1);
    actions->addWidget(cancel, 1);
    form->addLayout(actions);
    pages_->addWidget(setup);

    auto* prefScroll = new QScrollArea;
    prefScroll->setWidgetResizable(true);
    prefScroll->setFrameShape(QFrame::NoFrame);
    auto* prefBody = new QWidget;
    auto* prefColumn = new QVBoxLayout(prefBody);
    prefColumn->setContentsMargins(8, 8, 8, 8);
    prefColumn->setSpacing(6);
    prefColumn->addWidget(text(QStringLiteral("Bloodhound Preferences"), 15, theme::kText, QFont::DemiBold));
    auto* textWidget = new QCheckBox(QStringLiteral("Display Bloodhound Text Widget"));
    auto* intercept = new QCheckBox(QStringLiteral("Display Intercept Line & Marker"));
    intercept->setToolTip(QStringLiteral("Enable to display a semi-transparent Marker and dashed R&B line to the projected intercept point "
                                         "(based on follow & target markers speed and heading)"));
    auto* flash = new QCheckBox(QStringLiteral("Flash When Closing In"));
    flash->setToolTip(QStringLiteral("Flash the Bloodhound Text Widget and Pairing Line when getting close to the target"));
    auto* autoZoom = new QCheckBox(QStringLiteral("Auto Zoom"));
    autoZoom->setToolTip(QStringLiteral("Enable Auto Zoom feature to display paired markers in map view when tool is first launched"));
    for (QCheckBox* b : {textWidget, intercept, flash, autoZoom}) {
        prefColumn->addWidget(b);
    }
    auto* grid = new QFormLayout;
    grid->setLabelAlignment(Qt::AlignLeft);
    const auto seconds = [](double v) {
        auto* s = new QDoubleSpinBox;
        s->setRange(1, 36000);
        s->setDecimals(0);
        s->setSuffix(QStringLiteral(" s"));
        s->setValue(v);
        return s;
    };
    const RangeTools::HoundPrefs now = tools_->prefs();
    auto* flashEta = seconds(now.flashEtaS);
    flashEta->setToolTip(QStringLiteral("Specify the ETA in seconds for when to flash when closing in"));
    auto* outerMiddle = seconds(now.outerMiddleS);
    outerMiddle->setToolTip(QStringLiteral("Specify the ETA in seconds for the outer/middle radius"));
    auto* middleInner = seconds(now.middleInnerS);
    middleInner->setToolTip(QStringLiteral("Specify the ETA in seconds for the middle/inner radius"));
    grid->addRow(QStringLiteral("Flash ETA Threshold"), flashEta);
    grid->addRow(QStringLiteral("Outer/Middle ETA Threshold"), outerMiddle);
    grid->addRow(QStringLiteral("Middle/Inner ETA Threshold"), middleInner);
    const auto colour = [](const QColor& c, const QString& tip) {
        auto* b = new ColourButton(false);
        b->setColour(c);
        b->setToolTip(tip);
        return b;
    };
    auto* outer = colour(now.outer, QStringLiteral("Set the color of the bloodhound line's outer radius"));
    auto* middle = colour(now.middle, QStringLiteral("Set the color of the bloodhound line's middle radius"));
    auto* inner = colour(now.inner, QStringLiteral("Set the color of the bloodhound line's inner radius"));
    auto* low = colour(now.lowSpeed, QStringLiteral("Set the color of the bloodhound line when intercept cannot be predicted due to the "
                                                     "follow marker's speed being too low"));
    auto* flashColour = colour(now.flashColour, QStringLiteral("Set the color of the bloodhound line's flash"));
    grid->addRow(QStringLiteral("Outer ETA Color"), outer);
    grid->addRow(QStringLiteral("Middle ETA Color"), middle);
    grid->addRow(QStringLiteral("Inner ETA Color"), inner);
    grid->addRow(QStringLiteral("Low Speed Color"), low);
    grid->addRow(QStringLiteral("Flash Color"), flashColour);
    prefColumn->addLayout(grid);
    prefColumn->addStretch(1);
    auto* done = wide(QStringLiteral("Done"));
    prefColumn->addWidget(done);
    prefScroll->setWidget(prefBody);
    pages_->addWidget(prefScroll);
    textWidget->setChecked(now.textWidget);
    intercept->setChecked(now.intercept);
    flash->setChecked(now.flash);
    autoZoom->setChecked(now.autoZoom);
    const auto save = [=, this] {
        RangeTools::HoundPrefs p = tools_->prefs();
        p.textWidget = textWidget->isChecked();
        p.intercept = intercept->isChecked();
        p.flash = flash->isChecked();
        p.autoZoom = autoZoom->isChecked();
        p.flashEtaS = flashEta->value();
        p.outerMiddleS = outerMiddle->value();
        p.middleInnerS = middleInner->value();
        p.outer = outer->colour();
        p.middle = middle->colour();
        p.inner = inner->colour();
        p.lowSpeed = low->colour();
        p.flashColour = flashColour->colour();
        tools_->setPrefs(p);
    };
    for (QCheckBox* b : {textWidget, intercept, flash, autoZoom}) {
        connect(b, &QCheckBox::toggled, this, save);
    }
    for (QDoubleSpinBox* s : {flashEta, outerMiddle, middleInner}) {
        connect(s, &QDoubleSpinBox::valueChanged, this, save);
    }
    for (ColourButton* b : {outer, middle, inner, low, flashColour}) {
        b->onChanged = save;
    }

    connect(add, &QToolButton::clicked, this, &BloodhoundPane::showSetup);
    connect(compass, &QToolButton::clicked, tools_, [this] { tools_->openCompass(); });
    connect(prefs, &QToolButton::clicked, this, &BloodhoundPane::showPrefs);
    connect(done, &QPushButton::clicked, this, [this] { pages_->setCurrentIndex(0); });
    connect(fromButton_, &QPushButton::clicked, this, [this] { pick(true); });
    connect(toButton_, &QPushButton::clicked, this, [this] { pick(false); });
    connect(swap, &QPushButton::clicked, this, [this] {
        std::swap(from_, to_);
        refreshSetup();
    });
    connect(start_, &QPushButton::clicked, this, [this] {
        if (from_ && to_) {
            tools_->startHound(*from_, *to_);
            from_.reset();
            to_.reset();
            pages_->setCurrentIndex(0);
        }
    });
    connect(cancel, &QPushButton::clicked, this, [this] {
        from_.reset();
        to_.reset();
        pages_->setCurrentIndex(0);
    });
    connect(tools_, &RangeTools::houndsChanged, this, &BloodhoundPane::rebuild);
    connect(tools_, &RangeTools::readingsChanged, this, &BloodhoundPane::refreshReadings);
    rebuild();
}

void BloodhoundPane::showSetup() {
    from_.reset();
    to_.reset();
    if (tools_->hooks().self && tools_->hooks().self()) {
        RangeRef me;
        me.kind = RangeRef::Kind::Self;
        from_ = me;
    }
    refreshSetup();
    pages_->setCurrentIndex(1);
    if (!from_) {
        pick(true);
    } else {
        pick(false);
    }
}

void BloodhoundPane::showPrefs() { pages_->setCurrentIndex(2); }

void BloodhoundPane::pick(bool from) {
    const auto& hooks = tools_->hooks();
    if (!hooks.pickRef) {
        return;
    }
    hooks.pickRef(from ? QStringLiteral("Left click a map item to bloodhound from.") : QStringLiteral("Left click a map item to bloodhound to."),
                  false, [this, from](std::optional<RangeRef> ref) {
                      if (!ref) {
                          return;
                      }
                      (from ? from_ : to_) = *ref;
                      refreshSetup();
                      if (from && !to_) {
                          pick(false);
                      }
                  });
}

void BloodhoundPane::refreshSetup() {
    fromButton_->setText(from_ ? tools_->refName(*from_) : QStringLiteral("Select object to pair"));
    toButton_->setText(to_ ? tools_->refName(*to_) : QStringLiteral("Select object to pair"));
    start_->setEnabled(from_.has_value() && to_.has_value());
}

void BloodhoundPane::rebuild() {
    clearLayout(list_, 1);
    readings_.clear();
    const auto& hounds = tools_->hounds();
    count_->setText(QStringLiteral("%1 Bloodhounds").arg(hounds.size()));
    int at = 0;
    for (const RangeTools::Hound& h : hounds) {
        auto* row = new QWidget;
        row->setObjectName(QStringLiteral("HoundRow"));
        row->setStyleSheet(QStringLiteral("#HoundRow { background: #2D2D30; border-radius: 3px; }"));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(8, 6, 6, 6);
        auto* words = new QVBoxLayout;
        words->setSpacing(1);
        words->addWidget(text(QStringLiteral("%1  →  %2").arg(tools_->refName(h.from), tools_->refName(h.to)), 13, theme::kText, QFont::Bold));
        auto* reading = text(tools_->readingText(h), 12, theme::kTextDim);
        words->addWidget(reading);
        readings_.emplace_back(h.id, reading);
        line->addLayout(words, 1);
        const int id = h.id;
        auto* swap = rowTool(QStringLiteral("swap_vert"), QStringLiteral("Swap endpoints"));
        auto* zoom = rowTool(QStringLiteral("zoom_out_map"), QStringLiteral("Zoom to Selected"));
        auto* compass = rowTool(QStringLiteral("explore"), QStringLiteral("Compass"));
        auto* remove = rowTool(QStringLiteral("delete"), QStringLiteral("Remove Bloodhound"), QColor(0xFF, 0x48, 0x3B));
        for (QToolButton* b : {swap, zoom, compass, remove}) {
            line->addWidget(b);
        }
        connect(swap, &QToolButton::clicked, tools_, [this, id] { tools_->swapHound(id); });
        connect(zoom, &QToolButton::clicked, tools_, [this, id] { tools_->zoomHound(id); });
        connect(compass, &QToolButton::clicked, tools_, [this, id] { tools_->openCompass(id); });
        connect(remove, &QToolButton::clicked, tools_, [this, id] {
            if (confirmAction(window(), QStringLiteral("Are You Sure?"), QStringLiteral("Remove Bloodhound?"))) {
                tools_->removeHound(id);
            }
        });
        list_->insertWidget(at++, row);
    }
    if (hounds.empty()) {
        auto* empty = text(QStringLiteral("No bloodhounds. Press + to pair two map items, or use Bloodhound on a marker's menu."), 12,
                           theme::kTextMuted);
        empty->setWordWrap(true);
        list_->insertWidget(0, empty);
    }
}

void BloodhoundPane::refreshReadings() {
    for (const auto& [id, label] : readings_) {
        for (const RangeTools::Hound& h : tools_->hounds()) {
            if (h.id == id) {
                label->setText(tools_->readingText(h));
                label->setStyleSheet(QStringLiteral("color: %1;").arg(tools_->bandColour(h).name()));
            }
        }
    }
}

DeadReckoningPane::DeadReckoningPane(RangeTools* tools, QWidget* parent) : QWidget(parent), tools_(tools) {
    setStyleSheet(QString::fromLatin1(kPaneStyle) +
                  QStringLiteral("QPushButton#ReckonCancel { background: #000000; border: 1px solid #F1F1F1; border-radius: 3px; padding: 5px 10px; color: #F1F1F1; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    QHBoxLayout* bar = nullptr;
    column->addWidget(toolbar(bar));
    bar->addStretch(1);
    add_ = reportTool(QStringLiteral("add"), QStringLiteral("Add Dead Reckoning to Marker"));
    cancel_ = new QPushButton(QStringLiteral("Cancel"));
    cancel_->setObjectName(QStringLiteral("ReckonCancel"));
    cancel_->setCursor(Qt::PointingHandCursor);
    bar->addWidget(add_);
    bar->addWidget(cancel_);
    column->addWidget(rule());
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* body = new QWidget;
    list_ = new QVBoxLayout(body);
    list_->setContentsMargins(4, 6, 4, 6);
    list_->setSpacing(4);
    list_->addStretch(1);
    scroll->setWidget(body);
    column->addWidget(scroll, 1);
    connect(add_, &QToolButton::clicked, tools_, &RangeTools::addReckoning);
    connect(cancel_, &QPushButton::clicked, tools_, &RangeTools::cancelReckoning);
    connect(tools_, &RangeTools::reckonsChanged, this, &DeadReckoningPane::rebuild);
    rebuild();
}

void DeadReckoningPane::rebuild() {
    add_->setVisible(!tools_->pickingReckon());
    cancel_->setVisible(tools_->pickingReckon());
    clearLayout(list_, 1);
    int at = 0;
    for (const RangeTools::Reckon& r : tools_->reckons()) {
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(4, 4, 4, 4);
        line->setSpacing(6);
        auto* icon = new QLabel;
        if (tools_->hooks().iconOf) {
            icon->setPixmap(tools_->hooks().iconOf(r.item).pixmap(24, 24));
        }
        line->addWidget(icon);
        line->addWidget(text(r.item.name, 15, theme::kText, QFont::Bold), 1);
        auto* figures = new QGridLayout;
        figures->setHorizontalSpacing(6);
        figures->setVerticalSpacing(0);
        figures->addWidget(text(QStringLiteral("Speed:"), 11), 0, 0);
        figures->addWidget(text(QStringLiteral("%1 %2").arg(r.speed).arg(qs(nav::speedLabel(r.speedUnit))), 11), 0, 1, Qt::AlignRight);
        figures->addWidget(text(QStringLiteral("Bearing:"), 11), 1, 0);
        const QString unit = r.angleUnit == nav::AngleUnit::Mils ? QStringLiteral(" mils ") : QStringLiteral(" ° ");
        figures->addWidget(text(QStringLiteral("%1%2%3").arg(r.bearing).arg(unit, qs(nav::northSuffix(r.northRef))), 11), 1, 1, Qt::AlignRight);
        line->addLayout(figures);
        auto* edit = rowTool(QStringLiteral("edit"), QStringLiteral("Edit Dead Reckoning"));
        auto* stop = rowTool(QStringLiteral("delete"), QStringLiteral("Stop dead reckoning"), QColor(0xFF, 0x48, 0x3B));
        line->addWidget(edit);
        line->addWidget(stop);
        const RangeRef item = r.item;
        connect(edit, &QToolButton::clicked, tools_, [this, item] { tools_->editReckoning(item); });
        connect(stop, &QToolButton::clicked, tools_, [this, item] {
            if (confirmAction(window(), QStringLiteral("Are You Sure?"),
                              QStringLiteral("Are you sure you want to stop dead reckoning for %1?").arg(item.name))) {
                tools_->stopReckoning(item.id);
            }
        });
        list_->insertWidget(at++, row);
    }
}

BullseyePane::BullseyePane(RangeTools* tools, QWidget* parent) : QWidget(parent), tools_(tools) {
    setStyleSheet(QString::fromLatin1(kPaneStyle));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(8);
    auto* form = new QGridLayout;
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(8);
    name_ = new QLineEdit;
    centre_ = new QPushButton;
    centre_->setObjectName(QStringLiteral("RangePick"));
    centre_->setCursor(Qt::PointingHandCursor);
    centre_->setToolTip(QStringLiteral("Click to type a new center, or use Move on the Bullseye's menu"));
    direction_ = new QComboBox;
    direction_->addItems({QStringLiteral("From Center"), QStringLiteral("To Center")});
    angle_ = new QComboBox;
    angle_->addItems({QStringLiteral("Degrees"), QStringLiteral("Mils")});
    north_ = new QComboBox;
    north_->addItem(QStringLiteral("MZ"), static_cast<int>(nav::NorthRef::Magnetic));
    north_->addItem(QStringLiteral("TN"), static_cast<int>(nav::NorthRef::True));
    north_->addItem(QStringLiteral("GN"), static_cast<int>(nav::NorthRef::Grid));
    north_->setItemData(0, QStringLiteral("Magnetic"), Qt::ToolTipRole);
    north_->setItemData(1, QStringLiteral("True north"), Qt::ToolTipRole);
    north_->setItemData(2, QStringLiteral("Grid north"), Qt::ToolTipRole);
    radius_ = new QDoubleSpinBox;
    radius_->setRange(1, 2000000);
    radius_->setDecimals(2);
    radius_->setSuffix(QStringLiteral(" m"));
    rings_ = new QCheckBox(QStringLiteral("Show Range Rings"));
    ringRadius_ = new QDoubleSpinBox;
    ringRadius_->setRange(1, 2000000);
    ringRadius_->setDecimals(2);
    ringRadius_->setSuffix(QStringLiteral(" m"));
    ringCount_ = text(QString(), 13);
    less_ = rowTool(QStringLiteral("remove"), QStringLiteral("Fewer rings"));
    more_ = rowTool(QStringLiteral("add"), QStringLiteral("More rings"));
    remarks_ = new QLineEdit;
    const auto label = [](const QString& t) {
        auto* l = text(t, 13);
        l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return l;
    };
    form->addWidget(label(QStringLiteral("Name")), 0, 0);
    form->addWidget(name_, 0, 1);
    form->addWidget(label(QStringLiteral("Center")), 1, 0);
    form->addWidget(centre_, 1, 1);
    form->addWidget(label(QStringLiteral("Direction")), 2, 0);
    auto* directionRow = new QHBoxLayout;
    directionRow->addWidget(direction_, 1);
    directionRow->addWidget(angle_, 1);
    directionRow->addWidget(north_);
    form->addLayout(directionRow, 2, 1);
    form->addWidget(label(QStringLiteral("Bullseye Radius")), 3, 0);
    form->addWidget(radius_, 3, 1);
    form->addWidget(rings_, 4, 1);
    form->addWidget(label(QStringLiteral("Ring Radius")), 5, 0);
    form->addWidget(ringRadius_, 5, 1);
    form->addWidget(label(QStringLiteral("Rings")), 6, 0);
    auto* ringRow = new QHBoxLayout;
    ringRow->addWidget(ringCount_);
    ringRow->addStretch(1);
    ringRow->addWidget(less_);
    ringRow->addWidget(more_);
    form->addLayout(ringRow, 6, 1);
    form->addWidget(label(QStringLiteral("Remarks")), 7, 0);
    form->addWidget(remarks_, 7, 1);
    form->setColumnStretch(1, 1);
    column->addLayout(form);
    column->addStretch(1);
    auto* actions = new QHBoxLayout;
    send_ = wide(QStringLiteral("Send"));
    remove_ = wide(QStringLiteral("Remove"));
    actions->addWidget(send_, 1);
    actions->addWidget(remove_, 1);
    column->addLayout(actions);

    connect(name_, &QLineEdit::editingFinished, this, &BullseyePane::commit);
    connect(remarks_, &QLineEdit::editingFinished, this, &BullseyePane::commit);
    connect(direction_, &QComboBox::currentIndexChanged, this, &BullseyePane::commit);
    connect(angle_, &QComboBox::currentIndexChanged, this, &BullseyePane::commit);
    connect(north_, &QComboBox::currentIndexChanged, this, &BullseyePane::commit);
    connect(radius_, &QDoubleSpinBox::editingFinished, this, &BullseyePane::commit);
    connect(ringRadius_, &QDoubleSpinBox::editingFinished, this, &BullseyePane::commit);
    connect(rings_, &QCheckBox::toggled, this, &BullseyePane::commit);
    connect(less_, &QToolButton::clicked, this, [this] {
        if (auto b = tools_->bullseye(uid_); b && b->ringNum > 1) {
            b->ringNum -= 1;
            tools_->updateBullseye(*b);
        }
    });
    connect(more_, &QToolButton::clicked, this, [this] {
        if (auto b = tools_->bullseye(uid_)) {
            if (b->ringNum >= nav::kMaxRings) {
                if (tools_->hooks().notify) {
                    tools_->hooks().notify(QStringLiteral("Can't have more than 25 rings"));
                }
                return;
            }
            b->ringNum += 1;
            tools_->updateBullseye(*b);
        }
    });
    connect(centre_, &QPushButton::clicked, this, [this] {
        auto b = tools_->bullseye(uid_);
        if (!b) {
            return;
        }
        QVBoxLayout* body = nullptr;
        QDialog* dialog = mapDialog(window(), QStringLiteral("Bullseye Center"), body);
        auto* edit = new QLineEdit;
        edit->setPlaceholderText(QStringLiteral("MGRS, lat lon, UTM or DMS"));
        edit->setMinimumWidth(300);
        body->addSpacing(10);
        body->addWidget(edit);
        body->addSpacing(20);
        auto* buttons = new QHBoxLayout;
        auto* ok = new QPushButton(QStringLiteral("OK"));
        auto* cancel = new QPushButton(QStringLiteral("Cancel"));
        for (QPushButton* p : {ok, cancel}) {
            p->setObjectName(QStringLiteral("MapDialogButton"));
            p->setMinimumSize(132, 30);
            p->setAutoDefault(false);
            buttons->addWidget(p);
        }
        body->addLayout(buttons);
        connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
        connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        connect(edit, &QLineEdit::returnPressed, ok, &QPushButton::click);
        edit->setFocus();
        const bool accepted = runCentred(window(), dialog) == QDialog::Accepted;
        const QString typed = edit->text();
        dialog->deleteLater();
        if (accepted && tools_->hooks().parseCoordinate) {
            if (const auto at = tools_->hooks().parseCoordinate(typed)) {
                b->centre = *at;
                tools_->updateBullseye(*b);
            }
        }
    });
    connect(send_, &QPushButton::clicked, this, [this] {
        commit();
        tools_->sendBullseye(uid_);
    });
    connect(remove_, &QPushButton::clicked, this, [this] { tools_->removeBullseye(uid_, true); });
    connect(tools_, &RangeTools::bullseyesChanged, this, &BullseyePane::load);
}

void BullseyePane::edit(const std::string& uid) {
    uid_ = uid;
    load();
}

void BullseyePane::load() {
    const auto b = tools_->bullseye(uid_);
    setEnabled(b.has_value());
    if (!b) {
        return;
    }
    loading_ = true;
    const QSignalBlocker q1(name_), q2(direction_), q3(angle_), q4(north_), q5(radius_), q6(rings_), q7(ringRadius_), q8(remarks_);
    name_->setText(qs(b->title));
    const QString coordinate = tools_->hooks().formatCoordinate ? tools_->hooks().formatCoordinate(b->centre.lat, b->centre.lon)
                                                                : QStringLiteral("%1, %2").arg(b->centre.lat).arg(b->centre.lon);
    centre_->setText(coordinate);
    direction_->setCurrentIndex(b->edgeToCenter ? 1 : 0);
    angle_->setCurrentIndex(b->mils ? 1 : 0);
    north_->setCurrentIndex(north_->findData(static_cast<int>(b->bearingRef)));
    radius_->setValue(b->radiusM);
    rings_->setChecked(b->rangeRingVisible);
    ringRadius_->setValue(b->ringDistM);
    ringRadius_->setEnabled(b->rangeRingVisible);
    less_->setEnabled(b->rangeRingVisible && b->ringNum > 1);
    more_->setEnabled(b->rangeRingVisible);
    ringCount_->setText(QStringLiteral("%1").arg(b->ringNum, 2, 10, QLatin1Char('0')));
    remarks_->setText(qs(b->remarks));
    send_->setEnabled(tools_->ownBullseye(uid_));
    loading_ = false;
}

void BullseyePane::commit() {
    if (loading_) {
        return;
    }
    auto b = tools_->bullseye(uid_);
    if (!b) {
        return;
    }
    const QString title = name_->text().trimmed();
    if (!title.isEmpty()) {
        b->title = title.toStdString();
    }
    b->edgeToCenter = direction_->currentIndex() == 1;
    b->mils = angle_->currentIndex() == 1;
    b->bearingRef = static_cast<nav::NorthRef>(north_->currentData().toInt());
    b->radiusM = radius_->value();
    b->rangeRingVisible = rings_->isChecked();
    b->hasRangeRings = true;
    if (b->rangeRingVisible && ringRadius_->value() * b->ringNum > 4.0 * std::max(1.0, b->radiusM) && b->ringNum > 1) {
        if (tools_->hooks().notify) {
            tools_->hooks().notify(QStringLiteral("Radius too large, reduce radius or number of rings."));
        }
    }
    b->ringDistM = ringRadius_->value();
    b->remarks = remarks_->text().toStdString();
    tools_->updateBullseye(*b);
}

ResectionPane::ResectionPane(RangeTools* tools, QWidget* parent) : QWidget(parent), tools_(tools) {
    setStyleSheet(QString::fromLatin1(kPaneStyle));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    QHBoxLayout* bar = nullptr;
    column->addWidget(toolbar(bar));
    auto* help = text(QStringLiteral("Take bearings to two or more points you can see and know on the map."), 11, theme::kTextDim);
    help->setWordWrap(true);
    bar->addWidget(help, 1);
    auto* add = reportTool(QStringLiteral("add"), QStringLiteral("Add a known point and your bearing to it"));
    auto* clear = reportTool(QStringLiteral("delete_sweep"), QStringLiteral("Clear all bearings"));
    bar->addWidget(add);
    bar->addWidget(clear);
    column->addWidget(rule());
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* body = new QWidget;
    list_ = new QVBoxLayout(body);
    list_->setContentsMargins(6, 6, 6, 6);
    list_->setSpacing(4);
    list_->addStretch(1);
    scroll->setWidget(body);
    column->addWidget(scroll, 1);
    column->addWidget(rule());
    auto* foot = new QWidget;
    auto* footColumn = new QVBoxLayout(foot);
    footColumn->setContentsMargins(8, 8, 8, 8);
    result_ = text(QString(), 13);
    result_->setWordWrap(true);
    footColumn->addWidget(result_);
    auto* actions = new QHBoxLayout;
    setLocation_ = wide(QStringLiteral("Set My Location"));
    drop_ = wide(QStringLiteral("Drop Marker"));
    actions->addWidget(setLocation_, 1);
    actions->addWidget(drop_, 1);
    footColumn->addLayout(actions);
    column->addWidget(foot);
    connect(add, &QToolButton::clicked, tools_, &RangeTools::addSight);
    connect(clear, &QToolButton::clicked, tools_, &RangeTools::clearSights);
    connect(setLocation_, &QPushButton::clicked, this, [this] {
        if (const auto fix = tools_->resectionFix(); fix && tools_->hooks().setLocation) {
            tools_->hooks().setLocation(fix->at.lat, fix->at.lon);
        }
    });
    connect(drop_, &QPushButton::clicked, this, [this] {
        if (const auto fix = tools_->resectionFix(); fix && tools_->hooks().dropMarker) {
            tools_->hooks().dropMarker(fix->at.lat, fix->at.lon, QStringLiteral("Resection"));
        }
    });
    connect(tools_, &RangeTools::sightsChanged, this, &ResectionPane::rebuild);
    rebuild();
}

void ResectionPane::rebuild() {
    clearLayout(list_, 1);
    int at = 0;
    const auto& sights = tools_->sights();
    for (std::size_t i = 0; i < sights.size(); ++i) {
        const RangeTools::Sight& s = sights[i];
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(2, 2, 2, 2);
        line->setSpacing(6);
        auto* words = new QVBoxLayout;
        words->setSpacing(0);
        words->addWidget(text(tools_->refName(s.landmark), 13, theme::kText, QFont::Bold));
        const QString coordinate = tools_->hooks().formatCoordinate ? tools_->hooks().formatCoordinate(s.landmark.lat, s.landmark.lon)
                                                                    : QString();
        words->addWidget(text(coordinate.section(QLatin1Char('\n'), 0, 0), 11, theme::kTextDim));
        line->addLayout(words, 1);
        auto* bearing = new QDoubleSpinBox;
        bearing->setRange(0, 359.9);
        bearing->setDecimals(1);
        bearing->setWrapping(true);
        bearing->setSuffix(QStringLiteral("°") + qs(nav::northSuffix(s.ref)));
        bearing->setValue(s.bearing);
        bearing->setToolTip(QStringLiteral("Your bearing to it"));
        line->addWidget(bearing);
        auto* remove = rowTool(QStringLiteral("delete"), QStringLiteral("Remove"), QColor(0xFF, 0x48, 0x3B));
        line->addWidget(remove);
        const nav::NorthRef ref = s.ref;
        connect(bearing, &QDoubleSpinBox::editingFinished, tools_, [this, i, bearing, ref] { tools_->setSightBearing(i, bearing->value(), ref); });
        connect(remove, &QToolButton::clicked, tools_, [this, i] { tools_->removeSight(i); });
        list_->insertWidget(at++, row);
    }
    refreshFix();
}

void ResectionPane::refreshFix() {
    const auto fix = tools_->resectionFix();
    setLocation_->setEnabled(fix.has_value());
    drop_->setEnabled(fix.has_value());
    if (tools_->sights().size() < 2) {
        result_->setText(QStringLiteral("Add at least two bearings."));
        return;
    }
    if (!fix) {
        result_->setText(QStringLiteral("Those bearings do not cross in front of you. Check them, or add another."));
        return;
    }
    const QString coordinate = tools_->hooks().formatCoordinate ? tools_->hooks().formatCoordinate(fix->at.lat, fix->at.lon) : QString();
    const bool metric = tools_->hooks().metric ? tools_->hooks().metric() : false;
    QString line = QStringLiteral("You are at\n%1").arg(coordinate);
    if (fix->errorM > 0.0) {
        line += QStringLiteral("\n± %1").arg(qs(geo::formatDistance(fix->errorM, metric)));
    }
    result_->setText(line);
}

}  // namespace sa::app
