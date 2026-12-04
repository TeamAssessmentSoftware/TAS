#include "ReportPanes.h"
#include "Product.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDoubleValidator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QTimeZone>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "Icons.h"
#include "MapRadial.h"
#include "Reports.h"
#include "Theme.h"
#include "sa/datapkg/Zip.h"

namespace sa::app {
namespace {

using reports::Field;
using reports::Geometry;
using reports::Kind;

QString qs(const std::string& s) { return QString::fromStdString(s); }

const QStringList kLocationOptions{QStringLiteral("Use my current location"), QStringLiteral("Based on map click"),
                                   QStringLiteral("Enter coordinates"),        QStringLiteral("Use current map view"),
                                   QStringLiteral("Define location boundary"), QStringLiteral("Define Route")};
constexpr int kRouteOption = 5;

QLabel* text(const QString& t, int px = 12, const QColor& ink = theme::kText) {
    auto* l = new QLabel(t);
    l->setFont(theme::ui(px));
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, ink);
    l->setPalette(p);
    return l;
}

QToolButton* smallButton(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("ReportRowTool"));
    b->setIcon(icons::icon(icon, theme::kText, theme::kText, theme::kText));
    b->setIconSize(QSize(18, 18));
    b->setFixedSize(28, 28);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QString humanSize(qint64 bytes) {
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

QString escapeXml(const QString& s) { return s.toHtmlEscaped(); }

QString coordinates(const Geometry& g) {
    QStringList out;
    auto points = g.points;
    if (g.shape == Geometry::Shape::Polygon && !points.empty()) {
        points.push_back(points.front());
    }
    for (const auto& [lat, lon] : points) {
        out << QStringLiteral("%1,%2,0").arg(lon, 0, 'f', 7).arg(lat, 0, 'f', 7);
    }
    return out.join(QLatin1Char(' '));
}

void flatten(const std::vector<Field>& fields, std::vector<std::pair<QString, QString>>& rows) {
    for (const Field& f : fields) {
        switch (f.kind) {
        case Kind::Section:
            flatten(f.children, rows);
            break;
        case Kind::List: {
            QStringList picked;
            for (const Field& c : f.children) {
                if (c.selected) {
                    picked << qs(c.title);
                }
            }
            if (!picked.isEmpty()) {
                rows.emplace_back(qs(f.title), picked.join(QStringLiteral(", ")));
            }
            for (const Field& c : f.children) {
                if (c.selected && c.kind == Kind::Section) {
                    flatten(c.children, rows);
                }
            }
            break;
        }
        case Kind::Option:
            if (!f.value.empty()) {
                QString v = qs(f.value);
                if (f.type == "dateTime") {
                    v = reportDate(f.value);
                } else if (f.type == "rangeBearing") {
                    if (const auto rb = reports::parseRangeBearing(f.value)) {
                        v = QStringLiteral("%1 m, %2°").arg(rb->first).arg(rb->second);
                    }
                }
                rows.emplace_back(qs(f.title), v);
            }
            break;
        }
    }
}

class LocationField : public QWidget {
public:
    LocationField(std::string* wkt, bool routeOnly, std::function<QString(const std::string&)> describe,
                  std::function<void(int option, std::function<void(std::string)>)> choose, std::function<void(const std::string&)> pan,
                  std::function<void()> changed)
        : wkt_(wkt),
          routeOnly_(routeOnly),
          describe_(std::move(describe)),
          choose_(std::move(choose)),
          pan_(std::move(pan)),
          changed_(std::move(changed)),
          box_(new QVBoxLayout(this)) {
        box_->setContentsMargins(0, 0, 0, 0);
        refill();
    }

    void refill() {
        while (QLayoutItem* item = box_->takeAt(0)) {
            if (QWidget* w = item->widget()) {
                w->deleteLater();
            }
            delete item;
        }
        if (wkt_->empty()) {
            if (routeOnly_) {
                auto* b = new QPushButton(QStringLiteral("Define Route"));
                b->setObjectName(QStringLiteral("MapDialogButton"));
                b->setMinimumHeight(28);
                connect(b, &QPushButton::clicked, this, [this] { run(kRouteOption); });
                box_->addWidget(b);
                return;
            }
            auto* combo = new QComboBox;
            combo->addItem(QString());
            combo->addItems(kLocationOptions);
            connect(combo, &QComboBox::activated, this, [this, combo](int index) {
                combo->setCurrentIndex(0);
                if (index > 0) {
                    run(index - 1);
                }
            });
            box_->addWidget(combo);
            return;
        }
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        auto* label = text(describe_(*wkt_), 12, theme::kText);
        label->setWordWrap(true);
        line->addWidget(label, 1);
        auto* pan = smallButton(QStringLiteral("near_me"), QStringLiteral("Pan to"));
        auto* clear = smallButton(QStringLiteral("close"), QStringLiteral("Clear"));
        auto* edit = smallButton(QStringLiteral("edit"), QStringLiteral("Change"));
        line->addWidget(pan);
        line->addWidget(clear);
        line->addWidget(edit);
        connect(pan, &QToolButton::clicked, this, [this] { pan_(*wkt_); });
        connect(clear, &QToolButton::clicked, this, [this] { set(std::string()); });
        connect(edit, &QToolButton::clicked, this, [this, edit] {
            if (routeOnly_) {
                run(kRouteOption);
                return;
            }
            QMenu menu(this);
            for (int i = 0; i < kLocationOptions.size(); ++i) {
                menu.addAction(kLocationOptions[i], this, [this, i] { run(i); });
            }
            menu.exec(edit->mapToGlobal(QPoint(0, edit->height())));
        });
        box_->addWidget(row);
    }

private:
    void run(int option) {
        QPointer<LocationField> self(this);
        choose_(option, [self](std::string value) {
            if (self && !value.empty()) {
                self->set(std::move(value));
            }
        });
    }

    void set(std::string value) {
        *wkt_ = std::move(value);
        changed_();
        refill();
    }

    std::string* wkt_;
    bool routeOnly_;
    std::function<QString(const std::string&)> describe_;
    std::function<void(int, std::function<void(std::string)>)> choose_;
    std::function<void(const std::string&)> pan_;
    std::function<void()> changed_;
    QVBoxLayout* box_;
};

}  // namespace

ReportDetailsPane::ReportDetailsPane(Reports* reports, QWidget* parent) : QWidget(parent), reports_(reports) {
    setStyleSheet(QStringLiteral(
        "QToolButton#ReportTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
        "QToolButton#ReportTool:hover { background: #3E3E40; }"
        "QToolButton#ReportTool:disabled { background: #3A3A3C; border-color: #3F3F46; }"
        "QToolButton#ReportRowTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 2px; }"
        "QToolButton#ReportRowTool:hover { background: #3E3E40; }"
        "QToolButton#ReportSection { background: transparent; border: none; color: #F1F1F1; padding: 6px 0px; }"
        "#ReportForm QLabel, #ReportForm QCheckBox { background: transparent; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 6, 0, 0);
    column->setSpacing(4);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(10, 0, 8, 0);
    head->setSpacing(6);
    title_ = text(QString(), 17);
    title_->setWordWrap(true);
    head->addWidget(title_, 1);
    delete_ = reportTool(QStringLiteral("delete"), QStringLiteral("Delete Report"));
    attach_ = reportTool(QStringLiteral("attach_file"), QStringLiteral("Add attachment"));
    publish_ = reportTool(QStringLiteral("cloud_upload"), QStringLiteral("Publish"));
    export_ = reportTool(QStringLiteral("ios_share"), QStringLiteral("Export"));
    for (QToolButton* b : {delete_, attach_, publish_, export_}) {
        head->addWidget(b, 0, Qt::AlignTop);
    }
    column->addLayout(head);
    loading_ = text(QStringLiteral("Retrieving Details"), 11, theme::kTextMuted);
    loading_->setContentsMargins(10, 0, 10, 0);
    loading_->hide();
    column->addWidget(loading_);
    scroll_ = new QScrollArea;
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    column->addWidget(scroll_, 1);
    saveTimer_.setSingleShot(true);
    saveTimer_.setInterval(400);
    connect(&saveTimer_, &QTimer::timeout, this, [this] {
        if (!id_.isEmpty() && reports_->entry(id_) != nullptr) {
            reports_->update(report_, attachments_);
        }
    });
    connect(reports_, &Reports::fetched, this, [this](const QString& id) {
        if (id == id_ && !saveTimer_.isActive()) {
            showReport(id);
        }
    });
    connect(delete_, &QToolButton::clicked, this, &ReportDetailsPane::removeNow);
    connect(attach_, &QToolButton::clicked, this, &ReportDetailsPane::addAttachment);
    connect(publish_, &QToolButton::clicked, this, &ReportDetailsPane::publishNow);
    connect(export_, &QToolButton::clicked, this, &ReportDetailsPane::exportKmz);
    build();
    refreshButtons();
}

void ReportDetailsPane::showReport(const QString& id) {
    if (id != id_ && saveTimer_.isActive()) {
        saveTimer_.stop();
        reports_->update(report_, attachments_);
    }
    const Reports::Entry* e = reports_->entry(id);
    if (e == nullptr) {
        return;
    }
    const int scrolled = id == id_ && scroll_->verticalScrollBar() != nullptr ? scroll_->verticalScrollBar()->value() : 0;
    id_ = id;
    report_ = e->report;
    attachments_ = e->attachments;
    ++generation_;
    loading_->setVisible(!e->full && reports_->online());
    build();
    refreshButtons();
    if (scrolled > 0) {
        QTimer::singleShot(0, this, [this, scrolled] { scroll_->verticalScrollBar()->setValue(scrolled); });
    }
}

void ReportDetailsPane::refreshButtons() {
    const Reports::Entry* e = id_.isEmpty() ? nullptr : reports_->entry(id_);
    if (!id_.isEmpty() && e == nullptr) {
        saveTimer_.stop();
        id_.clear();
        report_ = {};
        attachments_.clear();
        ++generation_;
        build();
    }
    const bool have = e != nullptr;
    delete_->setEnabled(have);
    attach_->setEnabled(have);
    export_->setEnabled(have);
    const bool pending = have && (e->draft || saveTimer_.isActive());
    publish_->setEnabled(pending && reports_->online());
    publish_->setToolTip(!have                  ? QStringLiteral("Publish")
                         : !pending             ? QStringLiteral("Published")
                         : reports_->online()   ? QStringLiteral("Publish to the TAK server")
                                                : QStringLiteral("Connect to a TAK server to publish"));
    if (have && !e->full && !reports_->online()) {
        loading_->setText(QStringLiteral("Only the summary is here; connect to the TAK server for the full report"));
        loading_->show();
    } else if (have && e->full) {
        loading_->hide();
        loading_->setText(QStringLiteral("Retrieving Details"));
    }
}

void ReportDetailsPane::leave() {
    if (saveTimer_.isActive()) {
        saveTimer_.stop();
        reports_->update(report_, attachments_);
    }
    const Reports::Entry* e = id_.isEmpty() ? nullptr : reports_->entry(id_);
    if (e == nullptr || !e->draft || !reports_->online()) {
        return;
    }
    const QString question = e->published
                                 ? QStringLiteral("Do you want to publish your changes to report %1? The report has changes that may be lost if you do not publish them.")
                                       .arg(qs(e->report.title))
                                 : QStringLiteral("Do you want to publish the report? You can always publish the report at a later time.");
    if (confirmAction(window(), e->published ? QStringLiteral("Publish changes?") : QStringLiteral("Publish New Report"), question)) {
        publishNow();
    }
}

void ReportDetailsPane::changedNow() {
    saveTimer_.start();
    refreshButtons();
}

QWidget* ReportDetailsPane::labelRow(const QString& title, bool required) {
    auto* w = new QWidget;
    auto* line = new QHBoxLayout(w);
    line->setContentsMargins(0, 8, 0, 1);
    line->setSpacing(6);
    line->addWidget(text(title, 12));
    if (required) {
        line->addWidget(text(QStringLiteral("Required"), 11, theme::kDanger));
    }
    line->addStretch(1);
    return w;
}

QString ReportDetailsPane::describeLocation(const std::string& wkt) const {
    const Geometry g = reports::parseWkt(wkt);
    const auto at = reports::anchor(g);
    if (!at) {
        return qs(wkt);
    }
    const auto& hooks = reports_->hooks();
    const QString where = hooks.formatLocation ? hooks.formatLocation(at->first, at->second)
                                               : QStringLiteral("%1, %2").arg(at->first, 0, 'f', 5).arg(at->second, 0, 'f', 5);
    if (g.shape == Geometry::Shape::Polygon) {
        return QStringLiteral("Area of %1 points around %2").arg(g.points.size()).arg(where);
    }
    if (g.shape == Geometry::Shape::Line) {
        return QStringLiteral("Route of %1 points from %2").arg(g.points.size()).arg(where);
    }
    return where;
}

QWidget* ReportDetailsPane::locationEditor(std::string* wkt) {
    const int gen = generation_;
    const auto& hooks = reports_->hooks();
    auto choose = [this, gen](int option, std::function<void(std::string)> done) {
        const auto& h = reports_->hooks();
        const auto guarded = [this, gen, done](std::string v) {
            if (gen == generation_) {
                done(std::move(v));
            }
        };
        const auto point = [](double lat, double lon) { return reports::toWkt({Geometry::Shape::Point, {{lat, lon}}}); };
        switch (option) {
        case 0: {
            const auto me = h.selfPosition ? h.selfPosition() : std::nullopt;
            if (!me) {
                if (h.notify) {
                    h.notify(QStringLiteral("No GPS: your location isn't known yet. Set it on the map or connect a receiver."));
                }
                return;
            }
            guarded(point(me->first, me->second));
            return;
        }
        case 1:
            if (h.pickPoint) {
                h.pickPoint(QStringLiteral("Click the map to mark location of the report"),
                            [guarded, point](double lat, double lon) { guarded(point(lat, lon)); });
            }
            return;
        case 2: {
            QVBoxLayout* body = nullptr;
            QDialog* dialog = mapDialog(window(), QStringLiteral("Enter coordinates"), body);
            auto* entry = new QLineEdit;
            entry->setPlaceholderText(QStringLiteral("MGRS, lat lon, UTM or DMS"));
            body->addSpacing(8);
            body->addWidget(entry);
            body->addSpacing(14);
            auto* buttons = new QHBoxLayout;
            auto* ok = new QPushButton(QStringLiteral("OK"));
            auto* cancel = new QPushButton(QStringLiteral("Cancel"));
            for (QPushButton* b : {ok, cancel}) {
                b->setObjectName(QStringLiteral("MapDialogButton"));
                b->setMinimumSize(132, 30);
                b->setAutoDefault(false);
                buttons->addWidget(b);
            }
            ok->setEnabled(false);
            body->addLayout(buttons);
            connect(entry, &QLineEdit::textChanged, dialog, [ok, &h](const QString& t) { ok->setEnabled(h.parseCoordinate && h.parseCoordinate(t)); });
            connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
            connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
            dialog->setFixedWidth(380);
            if (runCentred(window(), dialog) == QDialog::Accepted && h.parseCoordinate) {
                if (const auto at = h.parseCoordinate(entry->text())) {
                    guarded(point(at->first, at->second));
                }
            }
            dialog->deleteLater();
            return;
        }
        case 3: {
            const auto view = h.viewBounds ? h.viewBounds() : std::nullopt;
            if (!view) {
                return;
            }
            const auto [sw, ne] = *view;
            guarded(reports::toWkt({Geometry::Shape::Polygon, {{sw.first, sw.second}, {sw.first, ne.second}, {ne.first, ne.second}, {ne.first, sw.second}}}));
            return;
        }
        case 4:
        case 5:
            if (h.sketch) {
                const bool closed = option == 4;
                h.sketch(closed, [guarded, closed](std::vector<LatLon> pts) {
                    if (pts.size() >= (closed ? 3u : 2u)) {
                        guarded(reports::toWkt({closed ? Geometry::Shape::Polygon : Geometry::Shape::Line, std::move(pts)}));
                    }
                });
            }
            return;
        default:
            return;
        }
    };
    auto pan = [&hooks](const std::string& value) {
        if (const auto at = reports::anchor(reports::parseWkt(value)); at && hooks.goTo) {
            hooks.goTo(at->first, at->second);
        }
    };
    return new LocationField(wkt, false, [this](const std::string& v) { return describeLocation(v); }, choose, pan,
                             [this, gen] {
                                 if (gen == generation_) {
                                     changedNow();
                                 }
                             });
}

void ReportDetailsPane::addOption(QVBoxLayout* into, Field& f) {
    into->addWidget(labelRow(qs(f.title), f.required));
    Field* field = &f;
    if (f.type == "dateTime") {
        auto* edit = new QDateTimeEdit;
        edit->setCalendarPopup(true);
        edit->setTimeZone(QTimeZone::UTC);
        edit->setDisplayFormat(QStringLiteral("dd MMMM yyyy HH:mm"));
        const QDateTime floor(QDate(2000, 1, 1), QTime(0, 0), QTimeZone::UTC);
        edit->setMinimumDateTime(floor);
        edit->setSpecialValueText(QStringLiteral(" "));
        const auto ms = reports::parseIsoTime(f.value);
        edit->setDateTime(ms ? QDateTime::fromMSecsSinceEpoch(*ms, QTimeZone::UTC) : floor);
        connect(edit, &QDateTimeEdit::dateTimeChanged, this, [this, field, floor](const QDateTime& dt) {
            field->value = dt <= floor ? std::string() : reports::isoTime(dt.toMSecsSinceEpoch());
            changedNow();
        });
        into->addWidget(edit);
        return;
    }
    if (f.type == "time") {
        auto* edit = new QLineEdit;
        edit->setPlaceholderText(QStringLiteral("HH:MM"));
        edit->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("^[0-9]{0,2}(:[0-9]{0,2})?$")), edit));
        const QStringList parts = qs(f.value).split(QLatin1Char(':'));
        if (parts.size() >= 2) {
            edit->setText(QStringLiteral("%1:%2").arg(parts[0].toInt(), 2, 10, QLatin1Char('0')).arg(parts[1].toInt(), 2, 10, QLatin1Char('0')));
        }
        connect(edit, &QLineEdit::textEdited, this, [this, field](const QString& v) {
            const QStringList hm = v.split(QLatin1Char(':'));
            bool okH = false;
            bool okM = hm.size() < 2 || hm[1].isEmpty();
            const int h = hm[0].toInt(&okH);
            const int m = hm.size() >= 2 && !hm[1].isEmpty() ? hm[1].toInt(&okM) : 0;
            field->value = okH && okM && m < 60 && (h > 0 || m > 0) ? QStringLiteral("%1:%2:00").arg(h, 2, 10, QLatin1Char('0')).arg(m, 2, 10, QLatin1Char('0')).toStdString()
                                                                    : std::string();
            changedNow();
        });
        into->addWidget(edit);
        return;
    }
    if (f.type == "geometry") {
        into->addWidget(locationEditor(&f.value));
        return;
    }
    if (f.type == "route") {
        const int gen = generation_;
        const auto& hooks = reports_->hooks();
        auto choose = [this, gen](int, std::function<void(std::string)> done) {
            const auto& h = reports_->hooks();
            if (!h.sketch) {
                return;
            }
            h.sketch(false, [this, gen, done](std::vector<LatLon> pts) {
                if (gen == generation_ && pts.size() >= 2) {
                    done(reports::toWkt({Geometry::Shape::Line, std::move(pts)}));
                }
            });
        };
        auto pan = [&hooks](const std::string& value) {
            if (const auto at = reports::anchor(reports::parseWkt(value)); at && hooks.goTo) {
                hooks.goTo(at->first, at->second);
            }
        };
        into->addWidget(new LocationField(&f.value, true, [this](const std::string& v) { return describeLocation(v); }, choose, pan,
                                          [this, gen] {
                                              if (gen == generation_) {
                                                  changedNow();
                                              }
                                          }));
        return;
    }
    if (f.type == "rangeBearing") {
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        auto* range = new QLineEdit;
        auto* bearing = new QLineEdit;
        range->setValidator(new QDoubleValidator(0.0, 1e8, 2, range));
        bearing->setValidator(new QDoubleValidator(0.0, 360.0, 2, bearing));
        if (const auto rb = reports::parseRangeBearing(f.value)) {
            range->setText(QString::number(rb->first));
            bearing->setText(QString::number(rb->second));
        }
        line->addWidget(range, 1);
        line->addWidget(text(QStringLiteral("m"), 12, theme::kTextDim));
        line->addSpacing(8);
        line->addWidget(bearing, 1);
        line->addWidget(text(QStringLiteral("°"), 12, theme::kTextDim));
        const auto store = [this, field, range, bearing] {
            bool okR = false;
            bool okB = false;
            const double r = range->text().toDouble(&okR);
            const double b = bearing->text().toDouble(&okB);
            field->value = okR && okB ? reports::rangeBearing(r, b) : std::string();
            changedNow();
        };
        connect(range, &QLineEdit::textEdited, this, store);
        connect(bearing, &QLineEdit::textEdited, this, store);
        into->addWidget(row);
        return;
    }
    auto* edit = new QLineEdit(qs(f.value));
    if (f.type == "number") {
        edit->setValidator(new QDoubleValidator(edit));
    }
    connect(edit, &QLineEdit::textEdited, this, [this, field](const QString& v) {
        field->value = v.toStdString();
        changedNow();
    });
    into->addWidget(edit);
}

void ReportDetailsPane::addList(QVBoxLayout* into, Field& f, int depth) {
    into->addWidget(labelRow(qs(f.title), f.required));
    Field* list = &f;
    if (!f.multiple) {
        auto* combo = new QComboBox;
        combo->addItem(QString());
        int current = 0;
        std::vector<QWidget*> panels;
        for (std::size_t i = 0; i < f.children.size(); ++i) {
            Field& c = f.children[i];
            combo->addItem(qs(c.title));
            if (c.selected && current == 0) {
                current = static_cast<int>(i) + 1;
            }
        }
        combo->setCurrentIndex(current);
        into->addWidget(combo);
        for (std::size_t i = 0; i < f.children.size(); ++i) {
            Field& c = f.children[i];
            if (c.kind != Kind::Section || c.children.empty()) {
                panels.push_back(nullptr);
                continue;
            }
            auto* panel = new QWidget;
            auto* box = new QVBoxLayout(panel);
            box->setContentsMargins(14, 0, 0, 0);
            box->setSpacing(2);
            for (Field& g : c.children) {
                addField(box, g, depth + 1);
            }
            panel->setVisible(static_cast<int>(i) + 1 == current);
            into->addWidget(panel);
            panels.push_back(panel);
        }
        connect(combo, &QComboBox::currentIndexChanged, this, [this, list, panels](int index) {
            for (std::size_t i = 0; i < list->children.size(); ++i) {
                list->children[i].selected = static_cast<int>(i) + 1 == index;
                if (panels[i] != nullptr) {
                    panels[i]->setVisible(list->children[i].selected);
                }
            }
            changedNow();
        });
        return;
    }
    for (Field& c : f.children) {
        Field* choice = &c;
        auto* box = new QCheckBox(qs(c.title));
        box->setChecked(c.selected);
        into->addWidget(box);
        QWidget* panel = nullptr;
        if (c.kind == Kind::Section && !c.children.empty()) {
            panel = new QWidget;
            auto* inner = new QVBoxLayout(panel);
            inner->setContentsMargins(22, 0, 0, 4);
            inner->setSpacing(2);
            for (Field& g : c.children) {
                addField(inner, g, depth + 1);
            }
            panel->setVisible(c.selected);
            into->addWidget(panel);
        }
        connect(box, &QCheckBox::toggled, this, [this, choice, panel](bool on) {
            choice->selected = on;
            if (panel != nullptr) {
                panel->setVisible(on);
            }
            changedNow();
        });
    }
}

void ReportDetailsPane::addField(QVBoxLayout* into, Field& f, int depth) {
    switch (f.kind) {
    case Kind::Option:
        addOption(into, f);
        return;
    case Kind::List:
        addList(into, f, depth);
        return;
    case Kind::Section:
        break;
    }
    auto* panel = new QWidget;
    auto* box = new QVBoxLayout(panel);
    box->setSpacing(2);
    if (depth == 0) {
        auto* header = new QToolButton;
        header->setObjectName(QStringLiteral("ReportSection"));
        header->setText(qs(f.title));
        header->setFont(theme::ui(16));
        header->setIcon(icons::icon(QStringLiteral("keyboard_arrow_down"), theme::kText, theme::kText, theme::kText));
        header->setIconSize(QSize(20, 20));
        header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        header->setCursor(Qt::PointingHandCursor);
        into->addSpacing(6);
        into->addWidget(header);
        box->setContentsMargins(0, 0, 0, 0);
        connect(header, &QToolButton::clicked, this, [header, panel] {
            panel->setVisible(!panel->isVisible());
            header->setIcon(icons::icon(panel->isVisible() ? QStringLiteral("keyboard_arrow_down") : QStringLiteral("chevron_right"), theme::kText,
                                        theme::kText, theme::kText));
        });
    } else {
        auto* title = text(qs(f.title), 12, theme::kTextDim);
        title->setFont(theme::ui(12, QFont::DemiBold));
        title->setContentsMargins(0, 8, 0, 0);
        into->addWidget(title);
        box->setContentsMargins(12, 0, 0, 0);
    }
    for (Field& c : f.children) {
        addField(box, c, depth + 1);
    }
    into->addWidget(panel);
}

void ReportDetailsPane::build() {
    if (QWidget* old = scroll_->takeWidget()) {
        old->deleteLater();
    }
    form_ = new QWidget;
    form_->setObjectName(QStringLiteral("ReportForm"));
    auto* col = new QVBoxLayout(form_);
    col->setContentsMargins(10, 2, 12, 14);
    col->setSpacing(2);
    if (id_.isEmpty()) {
        title_->setText(QString());
        auto* none = text(QStringLiteral("Open a report from the Reports list, or start one with + there."), 12, theme::kTextMuted);
        none->setWordWrap(true);
        col->addWidget(none);
        col->addStretch(1);
        scroll_->setWidget(form_);
        return;
    }
    title_->setText(qs(report_.title));
    auto* info = new QGridLayout;
    info->setHorizontalSpacing(14);
    info->setVerticalSpacing(3);
    const std::pair<QString, QString> facts[] = {{QStringLiteral("Filled By"), qs(report_.userCallsign)},
                                                 {QStringLiteral("Date"), reportDate(report_.dateTime)},
                                                 {QStringLiteral("Type"), qs(report_.type)}};
    int r = 0;
    for (const auto& [k, v] : facts) {
        info->addWidget(text(k, 12), r, 0);
        info->addWidget(text(v, 12, theme::kTextDim), r, 1);
        ++r;
    }
    info->setColumnStretch(1, 1);
    col->addLayout(info);

    const auto line = [this, col](const QString& label, std::string* target) {
        col->addWidget(labelRow(label, false));
        auto* edit = new QLineEdit(qs(*target));
        connect(edit, &QLineEdit::textEdited, this, [this, target](const QString& v) {
            *target = v.toStdString();
            changedNow();
        });
        col->addWidget(edit);
        return edit;
    };
    const auto combo = [this, col](const QString& label, const std::vector<std::string>& values, std::string* target) {
        col->addWidget(labelRow(label, false));
        auto* box = new QComboBox;
        for (const std::string& v : values) {
            box->addItem(qs(v));
        }
        if (!target->empty() && box->findText(qs(*target)) < 0) {
            box->addItem(qs(*target));
        }
        box->setCurrentText(qs(*target));
        connect(box, &QComboBox::currentTextChanged, this, [this, target](const QString& v) {
            *target = v.toStdString();
            changedNow();
        });
        col->addWidget(box);
    };
    QLineEdit* titleEdit = line(QStringLiteral("Title"), &report_.title);
    connect(titleEdit, &QLineEdit::textEdited, title_, &QLabel::setText);
    combo(QStringLiteral("Importance"), reports::kImportance, &report_.importance);
    line(QStringLiteral("User Description"), &report_.userDescription);
    line(QStringLiteral("Date and time description"), &report_.dateTimeDescription);
    col->addWidget(labelRow(QStringLiteral("Location"), report_.location.empty()));
    col->addWidget(locationEditor(&report_.location));
    line(QStringLiteral("Location Description"), &report_.locationDescription);
    combo(QStringLiteral("Scale"), reports::kScale, &report_.eventScale);
    line(QStringLiteral("Scale Description"), &report_.scaleDescription);
    combo(QStringLiteral("Status"), reports::kStatus, &report_.status);

    for (Field& f : report_.fields) {
        addField(col, f, 0);
    }

    if (!attachments_.empty()) {
        auto* head = text(QStringLiteral("Attachments"), 16);
        head->setContentsMargins(0, 14, 0, 4);
        col->addWidget(head);
        for (std::size_t i = 0; i < attachments_.size(); ++i) {
            auto* row = new QWidget;
            auto* rl = new QHBoxLayout(row);
            rl->setContentsMargins(0, 2, 0, 2);
            auto* icon = new QLabel;
            icon->setPixmap(icons::icon(QStringLiteral("attach_file")).pixmap(18, 18));
            rl->addWidget(icon);
            auto* name = text(qs(attachments_[i].name), 12);
            name->setToolTip(name->text());
            rl->addWidget(name, 1);
            rl->addWidget(text(humanSize(static_cast<qint64>(attachments_[i].data.size())), 11, theme::kTextMuted));
            auto* open = smallButton(QStringLiteral("open_in_new"), QStringLiteral("Open"));
            auto* drop = smallButton(QStringLiteral("delete"), QStringLiteral("Remove"));
            rl->addWidget(open);
            rl->addWidget(drop);
            connect(open, &QToolButton::clicked, this, [this, i] { openAttachment(i); });
            connect(drop, &QToolButton::clicked, this, [this, i] {
                if (i < attachments_.size() &&
                    confirmAction(window(), QStringLiteral("Remove Attachment"), QStringLiteral("Remove %1 from the report?").arg(qs(attachments_[i].name)))) {
                    attachments_.erase(attachments_.begin() + static_cast<std::ptrdiff_t>(i));
                    reports_->update(report_, attachments_);
                    ++generation_;
                    build();
                }
            });
            col->addWidget(row);
        }
    }
    col->addStretch(1);
    scroll_->setWidget(form_);
}

void ReportDetailsPane::addAttachment() {
    if (id_.isEmpty()) {
        return;
    }
    QSettings settings;
    const QStringList paths = QFileDialog::getOpenFileNames(
        this, QStringLiteral("Add attachment"), settings.value(QStringLiteral("reports/attachDir")).toString(),
        QStringLiteral("Image Files (*.png *.jpg *.jpeg);;Video Files (*.wmv *.mpg *.mp4 *.mp4v);;Audio Files (*.mp3);;Documents (*.pdf *.doc *.docx *.xls);;All Files (*.*)"));
    qint64 total = 0;
    for (const reports::Attachment& a : attachments_) {
        total += static_cast<qint64>(a.data.size());
    }
    for (const QString& path : paths) {
        settings.setValue(QStringLiteral("reports/attachDir"), QFileInfo(path).absolutePath());
        QFile f(path);
        if (f.size() + total > (55LL << 20)) {
            reports_->hooks().notify(QStringLiteral("%1 is too large: a report and its attachments must stay under 55 MB").arg(QFileInfo(path).fileName()));
            continue;
        }
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray bytes = f.readAll();
        total += bytes.size();
        QString name = QFileInfo(path).fileName();
        for (int n = 2; std::any_of(attachments_.begin(), attachments_.end(), [&name](const reports::Attachment& a) { return qs(a.name) == name; }); ++n) {
            name = QStringLiteral("%1 (%2).%3").arg(QFileInfo(path).completeBaseName()).arg(n).arg(QFileInfo(path).suffix());
        }
        attachments_.push_back({name.toStdString(), bytes.toStdString()});
    }
    if (!paths.isEmpty()) {
        reports_->update(report_, attachments_);
        ++generation_;
        build();
    }
}

void ReportDetailsPane::openAttachment(std::size_t index) {
    if (index >= attachments_.size()) {
        return;
    }
    if (!confirmAction(window(), QStringLiteral("Open File?"), QStringLiteral("You are about to open an external program. Do you want to continue?"))) {
        return;
    }
    const QString dir = reports_->folder() + QStringLiteral("/files/") + id_;
    QDir().mkpath(dir);
    const QString path = dir + QLatin1Char('/') + QFileInfo(qs(attachments_[index].name)).fileName();
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(attachments_[index].data.data(), static_cast<qint64>(attachments_[index].data.size()));
        f.commit();
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void ReportDetailsPane::exportKmz() {
    if (id_.isEmpty()) {
        return;
    }
    QString safe = qs(report_.title);
    for (QChar& c : safe) {
        if (!c.isLetterOrNumber() && c != QLatin1Char(' ') && c != QLatin1Char('-') && c != QLatin1Char('_')) {
            c = QLatin1Char('_');
        }
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/" SA_PRODUCT_SHORT "/Export");
    QDir().mkpath(dir);
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export"), dir + QLatin1Char('/') + safe + QStringLiteral(".kmz"),
                                                      QStringLiteral("kmz (.kmz)(*.kmz)"));
    if (path.isEmpty()) {
        return;
    }
    std::vector<std::pair<QString, QString>> rows{{QStringLiteral("Type"), qs(report_.type)},
                                                  {QStringLiteral("Filled By"), qs(report_.userCallsign)},
                                                  {QStringLiteral("Date"), reportDate(report_.dateTime)},
                                                  {QStringLiteral("Importance"), qs(report_.importance)},
                                                  {QStringLiteral("Status"), qs(report_.status)},
                                                  {QStringLiteral("Scale"), qs(report_.eventScale)},
                                                  {QStringLiteral("User Description"), qs(report_.userDescription)},
                                                  {QStringLiteral("Date and time description"), qs(report_.dateTimeDescription)},
                                                  {QStringLiteral("Location Description"), qs(report_.locationDescription)},
                                                  {QStringLiteral("Scale Description"), qs(report_.scaleDescription)}};
    flatten(report_.fields, rows);
    QString html = QStringLiteral("<table>");
    for (const auto& [k, v] : rows) {
        if (!v.isEmpty()) {
            html += QStringLiteral("<tr><td><b>%1</b></td><td>%2</td></tr>").arg(escapeXml(k), escapeXml(v));
        }
    }
    html += QStringLiteral("</table>");
    std::vector<datapkg::ZipEntry> entries;
    for (const reports::Attachment& a : attachments_) {
        const QString name = QFileInfo(qs(a.name)).fileName();
        entries.push_back({("files/" + name).toStdString(), a.data});
        const QString ext = QFileInfo(name).suffix().toLower();
        if (ext == QLatin1String("png") || ext == QLatin1String("jpg") || ext == QLatin1String("jpeg")) {
            html += QStringLiteral("<img style=\"max-width:500px;\" src=\"files/%1\">").arg(escapeXml(name));
        } else {
            html += QStringLiteral("<p><a href=\"files/%1\">%1</a></p>").arg(escapeXml(name));
        }
    }
    const Geometry g = reports::parseWkt(report_.location);
    QString geometry;
    switch (g.shape) {
    case Geometry::Shape::Point:
        geometry = QStringLiteral("<Point><coordinates>%1</coordinates></Point>").arg(coordinates(g));
        break;
    case Geometry::Shape::Line:
        geometry = QStringLiteral("<LineString><coordinates>%1</coordinates></LineString>").arg(coordinates(g));
        break;
    case Geometry::Shape::Polygon:
        geometry = QStringLiteral("<Polygon><outerBoundaryIs><LinearRing><coordinates>%1</coordinates></LinearRing></outerBoundaryIs></Polygon>")
                       .arg(coordinates(g));
        break;
    case Geometry::Shape::None:
        break;
    }
    const QString kml = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<kml xmlns=\"http://www.opengis.net/kml/2.2\"><Document><name>%1</name>"
                                       "<Placemark><name>%1</name><description><![CDATA[%2]]></description>%3</Placemark></Document></kml>")
                            .arg(escapeXml(qs(report_.title)), html, geometry);
    entries.insert(entries.begin(), {"doc.kml", kml.toStdString()});
    const std::string zip = datapkg::writeZip(entries);
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(zip.data(), static_cast<qint64>(zip.size())) == static_cast<qint64>(zip.size()) && f.commit()) {
        reports_->hooks().notify(QStringLiteral("Exported %1").arg(QFileInfo(path).fileName()));
    } else {
        reports_->hooks().notify(QStringLiteral("Couldn't write %1").arg(path));
    }
}

void ReportDetailsPane::publishNow() {
    if (id_.isEmpty()) {
        return;
    }
    if (saveTimer_.isActive()) {
        saveTimer_.stop();
        reports_->update(report_, attachments_);
    }
    const auto missing = reports::missingRequired(report_);
    if (!missing.empty()) {
        QStringList names;
        for (const std::string& m : missing) {
            names << qs(m);
        }
        if (confirmAction(window(), QStringLiteral("Complete report?"),
                          QStringLiteral("Do you want to complete the report? It is still missing required fields: %1.").arg(names.join(QStringLiteral(", "))))) {
            return;
        }
    }
    reports_->publish(id_);
}

void ReportDetailsPane::removeNow() {
    if (id_.isEmpty()) {
        return;
    }
    if (confirmAction(window(), QStringLiteral("Delete Report"), QStringLiteral("Are you sure you want to delete report %1?").arg(qs(report_.title)))) {
        saveTimer_.stop();
        reports_->remove(id_);
    }
}

}  // namespace sa::app
