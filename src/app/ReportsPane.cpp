#include "ReportPanes.h"

#include <QCheckBox>
#include <QDateEdit>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimeZone>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "Icons.h"
#include "MapRadial.h"
#include "Reports.h"
#include "Theme.h"

namespace sa::app {
namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

class ClickRow : public QWidget {
public:
    std::function<void()> onClick;

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && onClick) {
            onClick();
        }
        QWidget::mousePressEvent(e);
    }
};

QLabel* cell(const QString& text, int px = 11, const QColor& ink = theme::kTextDim) {
    auto* l = new QLabel(text);
    l->setFont(theme::ui(px));
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, ink);
    l->setPalette(p);
    return l;
}

QToolButton* rowButton(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("ReportRowTool"));
    b->setIcon(icons::icon(icon, theme::kText, theme::kText, theme::kText));
    b->setIconSize(QSize(18, 18));
    b->setFixedSize(26, 26);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

const char* kSortNames[] = {"Date", "User Callsign", "Importance", "Status", "Title", "Type"};

}  // namespace

QString reportDate(const std::string& iso) {
    const auto ms = reports::parseIsoTime(iso);
    if (!ms) {
        return QString();
    }
    return QDateTime::fromMSecsSinceEpoch(*ms, QTimeZone::UTC).toString(QStringLiteral("dd MMM yy, HH:mm"));
}

QToolButton* reportTool(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("ReportTool"));
    b->setIcon(icons::icon(icon, theme::kText, theme::kText, theme::kTextDisabled));
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(34, 34);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QWidget* popupFrame(QWidget* anchor, QWidget* content) {
    auto* frame = new QFrame(anchor->window(), Qt::Popup);
    frame->setObjectName(QStringLiteral("ReportPopup"));
    frame->setStyleSheet(QStringLiteral("#ReportPopup { background: #3E3E42; border: 1px solid #55555A; }"
                                        "#ReportPopup QLabel, #ReportPopup QCheckBox { background: transparent; }"));
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->addWidget(content);
    return frame;
}

ReportFilterView::ReportFilterView(Reports* reports, QWidget* parent) : QWidget(parent), reports_(reports) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(2);
    view_ = new QCheckBox(QStringLiteral("Current map view"));
    column->addWidget(view_);
    range_ = new QCheckBox(QStringLiteral("Date Range"));
    column->addWidget(range_);
    auto* dates = new QGridLayout;
    dates->setContentsMargins(20, 2, 0, 6);
    dates->setHorizontalSpacing(6);
    from_ = new QDateEdit(QDate::currentDate().addDays(-30));
    to_ = new QDateEdit(QDate::currentDate());
    for (QDateEdit* d : {from_, to_}) {
        d->setCalendarPopup(true);
        d->setDisplayFormat(QStringLiteral("M/d/yyyy"));
        d->setEnabled(false);
    }
    dates->addWidget(new QLabel(QStringLiteral("From")), 0, 0, Qt::AlignRight);
    dates->addWidget(from_, 0, 1);
    dates->addWidget(new QLabel(QStringLiteral("To")), 1, 0, Qt::AlignRight);
    dates->addWidget(to_, 1, 1);
    column->addLayout(dates);
    const auto group = [this, column](Group& g, const QString& title) {
        g.head = new QCheckBox(title);
        column->addWidget(g.head);
        g.box = new QVBoxLayout;
        g.box->setContentsMargins(20, 0, 0, 6);
        g.box->setSpacing(1);
        column->addLayout(g.box);
        connect(g.head, &QCheckBox::clicked, this, [this, &g](bool on) {
            for (QCheckBox* b : g.items) {
                b->setChecked(on);
            }
            emit changed();
        });
    };
    group(types_, QStringLiteral("Report Types"));
    group(statuses_, QStringLiteral("Status"));
    group(importances_, QStringLiteral("Importance"));
    group(callsigns_, QStringLiteral("User Callsign"));
    QStringList statuses;
    for (const std::string& s : reports::kStatus) {
        statuses << qs(s);
    }
    QStringList importances;
    for (const std::string& s : reports::kImportance) {
        importances << qs(s);
    }
    fill(statuses_, statuses);
    fill(importances_, importances);
    auto* clearRow = new QHBoxLayout;
    clearRow->addStretch(1);
    auto* clearButton = new QToolButton;
    clearButton->setText(QStringLiteral("Clear filters"));
    clearButton->setObjectName(QStringLiteral("ReportClear"));
    clearButton->setCursor(Qt::PointingHandCursor);
    clearRow->addWidget(clearButton);
    column->addLayout(clearRow);
    connect(clearButton, &QToolButton::clicked, this, &ReportFilterView::clear);
    connect(view_, &QCheckBox::toggled, this, &ReportFilterView::changed);
    connect(range_, &QCheckBox::toggled, this, [this](bool on) {
        from_->setEnabled(on);
        to_->setEnabled(on);
        emit changed();
    });
    connect(from_, &QDateEdit::dateChanged, this, &ReportFilterView::changed);
    connect(to_, &QDateEdit::dateChanged, this, &ReportFilterView::changed);
    refreshChoices();
}

void ReportFilterView::fill(Group& g, const QStringList& values) {
    std::set<QString> keep;
    for (QCheckBox* b : g.items) {
        if (b->isChecked()) {
            keep.insert(b->text());
        }
        b->deleteLater();
    }
    g.items.clear();
    for (const QString& v : values) {
        auto* b = new QCheckBox(v);
        b->setChecked(keep.count(v) != 0);
        g.box->addWidget(b);
        g.items.push_back(b);
        connect(b, &QCheckBox::toggled, this, [this, &g] {
            const bool any = std::any_of(g.items.begin(), g.items.end(), [](QCheckBox* x) { return x->isChecked(); });
            g.head->setChecked(any);
            emit changed();
        });
    }
    g.head->setChecked(!keep.empty() && std::any_of(g.items.begin(), g.items.end(), [](QCheckBox* x) { return x->isChecked(); }));
}

void ReportFilterView::refreshChoices() {
    QStringList types;
    QStringList callsigns;
    if (reports_ != nullptr) {
        types = reports_->types();
        callsigns = reports_->callsigns();
    }
    const auto same = [](const Group& g, const QStringList& v) {
        if (g.items.size() != static_cast<std::size_t>(v.size())) {
            return false;
        }
        for (std::size_t i = 0; i < g.items.size(); ++i) {
            if (g.items[i]->text() != v[static_cast<qsizetype>(i)]) {
                return false;
            }
        }
        return true;
    };
    if (!same(types_, types)) {
        fill(types_, types);
    }
    if (!same(callsigns_, callsigns)) {
        fill(callsigns_, callsigns);
    }
}

std::set<std::string> ReportFilterView::picked(const Group& g) {
    std::set<std::string> out;
    for (QCheckBox* b : g.items) {
        if (b->isChecked()) {
            out.insert(b->text().toStdString());
        }
    }
    return out;
}

reports::Filter ReportFilterView::filter(const QString& text) const {
    reports::Filter f;
    f.text = text.trimmed().toStdString();
    if (view_->isChecked() && reports_ != nullptr && reports_->hooks().viewBounds) {
        f.view = reports_->hooks().viewBounds();
    }
    if (range_->isChecked()) {
        f.from = QDateTime(from_->date(), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        f.to = QDateTime(to_->date(), QTime(23, 59, 59, 999), QTimeZone::UTC).toMSecsSinceEpoch();
    }
    f.types = picked(types_);
    f.statuses = picked(statuses_);
    f.importances = picked(importances_);
    f.callsigns = picked(callsigns_);
    return f;
}

void ReportFilterView::clear() {
    {
        const QSignalBlocker block(this);
        view_->setChecked(false);
        range_->setChecked(false);
        for (Group* g : {&types_, &statuses_, &importances_, &callsigns_}) {
            for (QCheckBox* b : g->items) {
                b->setChecked(false);
            }
            g->head->setChecked(false);
        }
    }
    emit changed();
}

ReportsPane::ReportsPane(Reports* reports, QWidget* parent) : QWidget(parent), reports_(reports) {
    setStyleSheet(QStringLiteral(
        "QToolButton#ReportTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
        "QToolButton#ReportTool:hover { background: #3E3E40; }"
        "QToolButton#ReportTool:disabled { background: #3A3A3C; border-color: #3F3F46; }"
        "QToolButton#ReportRowTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 2px; }"
        "QToolButton#ReportRowTool:hover { background: #3E3E40; }"
        "#ReportRow { background: #252526; border-bottom: 1px solid #3F3F46; }"
        "#ReportRow:hover { background: #2D2D30; }"
        "#ReportHeader { background: #252526; border-bottom: 1px solid #3F3F46; }"
        "#ReportRow QLabel, #ReportHeader QLabel { background: transparent; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 6, 0, 0);
    column->setSpacing(6);
    auto* tools = new QHBoxLayout;
    tools->setContentsMargins(8, 0, 8, 0);
    tools->setSpacing(6);
    search_ = new QLineEdit;
    search_->setPlaceholderText(QStringLiteral("Filter..."));
    search_->setClearButtonEnabled(true);
    filterButton_ = reportTool(QStringLiteral("filter_alt"), QStringLiteral("Filter"));
    sortButton_ = reportTool(QStringLiteral("sort"), QStringLiteral("Sort"));
    add_ = reportTool(QStringLiteral("add"), QStringLiteral("Create new report"));
    tools->addWidget(search_, 1);
    tools->addWidget(filterButton_);
    tools->addWidget(sortButton_);
    tools->addWidget(add_);
    column->addLayout(tools);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* holder = new QWidget;
    rows_ = new QVBoxLayout(holder);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(0);
    scroll->setWidget(holder);
    column->addWidget(scroll, 1);

    filter_ = new ReportFilterView(reports_);
    filterPopup_ = popupFrame(this, filter_);
    connect(filter_, &ReportFilterView::changed, this, &ReportsPane::rebuild);
    connect(search_, &QLineEdit::textChanged, this, &ReportsPane::rebuild);
    connect(filterButton_, &QToolButton::clicked, this, [this] {
        filter_->refreshChoices();
        filterPopup_->adjustSize();
        const QPoint below = filterButton_->mapToGlobal(QPoint(filterButton_->width(), filterButton_->height() + 2));
        filterPopup_->move(below.x() - filterPopup_->width(), below.y());
        filterPopup_->show();
    });
    connect(sortButton_, &QToolButton::clicked, this, &ReportsPane::showSort);
    connect(add_, &QToolButton::clicked, this, [this] {
        QMenu menu(this);
        for (const reports::Template& t : reports_->templates()) {
            const QString type = qs(t.type);
            menu.addAction(type, this, [this, type] { reports_->create(type); });
        }
        menu.exec(add_->mapToGlobal(QPoint(add_->width() - menu.sizeHint().width(), add_->height() + 2)));
    });
}

void ReportsPane::showSort() {
    QMenu menu(this);
    for (int i = 0; i < 6; ++i) {
        const auto by = static_cast<reports::SortBy>(i);
        QString text = QString::fromLatin1(kSortNames[i]);
        if (by == sort_) {
            text = (descending_ ? QStringLiteral("▼ ") : QStringLiteral("▲ ")) + text;
        } else {
            text = QStringLiteral("    ") + text;
        }
        menu.addAction(text, this, [this, by] {
            if (by == sort_) {
                descending_ = !descending_;
            } else {
                sort_ = by;
                descending_ = by == reports::SortBy::Date;
            }
            rebuild();
        });
    }
    menu.exec(sortButton_->mapToGlobal(QPoint(sortButton_->width() - menu.sizeHint().width(), sortButton_->height() + 2)));
}

void ReportsPane::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    const bool wide = width() >= 620;
    if (wide != wide_) {
        wide_ = wide;
        rebuild();
    }
}

QWidget* ReportsPane::row(const reports::Report& r, bool draft) {
    auto* w = new ClickRow;
    w->setObjectName(QStringLiteral("ReportRow"));
    w->setAttribute(Qt::WA_StyledBackground);
    w->setCursor(Qt::PointingHandCursor);
    const QString id = qs(r.id);
    w->onClick = [this, id] { reports_->open(id); };
    auto* col = new QVBoxLayout(w);
    col->setContentsMargins(10, 6, 8, 6);
    col->setSpacing(1);
    auto* top = new QHBoxLayout;
    auto* title = cell(qs(r.title), 15, theme::kText);
    title->setTextInteractionFlags(Qt::NoTextInteraction);
    top->addWidget(title, 1);
    auto* del = rowButton(QStringLiteral("delete"), QStringLiteral("Delete Report"));
    auto* details = rowButton(QStringLiteral("description"), QStringLiteral("Details"));
    top->addWidget(del);
    top->addWidget(details);
    col->addLayout(top);
    auto* mid = new QHBoxLayout;
    mid->addWidget(cell(qs(r.type)));
    if (draft) {
        mid->addWidget(cell(QStringLiteral("Not published"), 11, theme::kWarn));
    }
    mid->addStretch(1);
    mid->addWidget(cell(qs(r.userCallsign)));
    col->addLayout(mid);
    auto* low = new QHBoxLayout;
    auto* importance = cell(qs(r.importance));
    importance->setMinimumWidth(100);
    low->addWidget(importance);
    low->addWidget(cell(qs(r.status)));
    low->addStretch(1);
    low->addWidget(cell(reportDate(r.dateTime)));
    col->addLayout(low);
    const QString name = qs(r.title);
    connect(details, &QToolButton::clicked, this, [this, id] { reports_->open(id); });
    connect(del, &QToolButton::clicked, this, [this, id, name] {
        if (confirmAction(window(), QStringLiteral("Delete Report"), QStringLiteral("Are you sure you want to delete report %1?").arg(name))) {
            reports_->remove(id);
        }
    });
    return w;
}

QWidget* ReportsPane::wideHeader() {
    auto* w = new QWidget;
    w->setObjectName(QStringLiteral("ReportHeader"));
    w->setAttribute(Qt::WA_StyledBackground);
    auto* line = new QHBoxLayout(w);
    line->setContentsMargins(10, 4, 8, 4);
    const auto head = [](const QString& t, int width) {
        auto* l = cell(t, 12, theme::kText);
        l->setFont(theme::ui(12, QFont::DemiBold));
        if (width > 0) {
            l->setFixedWidth(width);
        }
        return l;
    };
    line->addWidget(head(QStringLiteral("Title"), 0), 1);
    line->addWidget(head(QStringLiteral("Importance"), 84));
    line->addWidget(head(QStringLiteral("Status"), 96));
    line->addWidget(head(QStringLiteral("Type"), 104));
    line->addWidget(head(QStringLiteral("User Callsign"), 96));
    line->addWidget(head(QStringLiteral("Date"), 104));
    line->addSpacing(58);
    return w;
}

QWidget* ReportsPane::wideRow(const reports::Report& r, bool draft) {
    auto* w = new ClickRow;
    w->setObjectName(QStringLiteral("ReportRow"));
    w->setAttribute(Qt::WA_StyledBackground);
    w->setCursor(Qt::PointingHandCursor);
    const QString id = qs(r.id);
    const QString name = qs(r.title);
    w->onClick = [this, id] { reports_->open(id); };
    auto* line = new QHBoxLayout(w);
    line->setContentsMargins(10, 4, 8, 4);
    line->addWidget(cell(name + (draft ? QStringLiteral("  (not published)") : QString()), 14, theme::kText), 1);
    const auto fixed = [&line](const QString& t, int width) {
        auto* l = cell(t);
        l->setFixedWidth(width);
        line->addWidget(l);
    };
    fixed(qs(r.importance), 84);
    fixed(qs(r.status), 96);
    fixed(qs(r.type), 104);
    fixed(qs(r.userCallsign), 96);
    fixed(reportDate(r.dateTime), 104);
    auto* del = rowButton(QStringLiteral("delete"), QStringLiteral("Delete Report"));
    auto* details = rowButton(QStringLiteral("description"), QStringLiteral("Details"));
    line->addWidget(del);
    line->addWidget(details);
    connect(details, &QToolButton::clicked, this, [this, id] { reports_->open(id); });
    connect(del, &QToolButton::clicked, this, [this, id, name] {
        if (confirmAction(window(), QStringLiteral("Delete Report"), QStringLiteral("Are you sure you want to delete report %1?").arg(name))) {
            reports_->remove(id);
        }
    });
    return w;
}

void ReportsPane::rebuild() {
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    filter_->refreshChoices();
    const reports::Filter f = filter_->filter(search_->text());
    std::vector<reports::Report> list;
    for (reports::Report& r : reports_->all()) {
        if (reports::matches(r, f)) {
            list.push_back(std::move(r));
        }
    }
    reports::sortReports(list, sort_, descending_);
    const bool filtered = !f.text.empty() || f.view || f.from || !f.types.empty() || !f.statuses.empty() || !f.importances.empty() ||
                          !f.callsigns.empty();
    filterButton_->setIcon(icons::icon(QStringLiteral("filter_alt"), filtered ? theme::kTabLine : theme::kText, theme::kText, theme::kTextDisabled));
    if (wide_ && !list.empty()) {
        rows_->addWidget(wideHeader());
    }
    for (const reports::Report& r : list) {
        const Reports::Entry* e = reports_->entry(qs(r.id));
        const bool draft = e != nullptr && e->draft;
        rows_->addWidget(wide_ ? wideRow(r, draft) : row(r, draft));
    }
    if (list.empty()) {
        QString text = reports_->all().empty() ? QStringLiteral("No reports yet. Use + to start one.") : QStringLiteral("No reports match the filter.");
        if (!reports_->online()) {
            text += QStringLiteral("\n\nConnect to a TAK server to share reports with your team.");
        }
        auto* none = cell(text, 12, theme::kTextMuted);
        none->setWordWrap(true);
        none->setContentsMargins(12, 12, 12, 12);
        rows_->addWidget(none);
    }
    rows_->addStretch(1);
}

}  // namespace sa::app
